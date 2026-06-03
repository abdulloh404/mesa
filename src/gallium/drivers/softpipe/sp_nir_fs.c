/*
 * Copyright 2007 VMware, Inc.
 * SPDX-License-Identifier: MIT
 */

/* Fragment shaders executed through the nir_exec interpreter. */

#include "sp_context.h"
#include "sp_state.h"
#include "sp_nir_fs.h"
#include "sp_quad.h"

#include "pipe/p_state.h"
#include "pipe/p_defines.h"
#include "util/u_memory.h"


/*
 * fragment-shader backend.
 * Callbacks register on softpipe->nir_cb;
 * The run hook points nir_exec_state::invocation_slot at the per-quad quad_header,
 * and softpipe is the nir_exec private_data (bound at variant create).
 */

/* Screen-space barycentric weights at a sample point (w = 1 - u - v). */
struct barycentric {
   float u;
   float v;
   float w;
};

static inline struct barycentric
eval_barycentric(const struct sp_interp_coef *coef, float x, float y)
{
   struct barycentric b;
   b.u = coef->a0[0] + coef->dadx[0] * x + coef->dady[0] * y;
   b.v = coef->a0[1] + coef->dadx[1] * x + coef->dady[1] * y;
   b.w = 1.0f - b.u - b.v;
   return b;
}

/* Copy one quad's depth from src. */
static inline void
store_depth(nir_exec_state *state, struct quad_header *quad, nir_def *src)
{
   uint32_t *s = nir_exec_def_storage(state, src, 0);
   memcpy(quad->output.depth, s, sizeof(quad->output.depth));
}

/* Copy one quad's stencil from src (low byte per lane). */
static inline void
store_stencil(nir_exec_state *state, struct quad_header *quad, nir_def *src)
{
   uint32_t *s = nir_exec_def_storage(state, src, 0);
   nir_exec_foreach_wave(w)
      quad->output.stencil[w] = (uint8_t)s[w];
}

/* Copy all components of one quad of `src` into color buffer cb. */
static inline void
store_color(nir_exec_state *state, struct quad_header *quad,
            nir_def *src, unsigned cb)
{
   for (int c = 0; c < src->num_components; c++)
      memcpy(quad->output.color[cb][c],
             nir_exec_def_storage(state, src, c),
             sizeof(float) * NIR_EXEC_WAVESIZE);
}

/* Resolve gl_FrontFacing to a NIR bool (~0/0), not the TGSI float face;
 * facing==0 is front (TGSI Face = facing*-2+1 is positive for front). */
static void
exec_load_front_face(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct quad_header *quad = state->invocation_slot;
   const uint32_t val = quad->input.facing ? 0u : ~0u;
   uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);
   nir_exec_foreach_wave(w)
      dst[w] = val;
}

/* Build gl_FragCoord (x, y, interpolated z, 1/w).  Softpipe rasterizes in
 * upper-left window coords, so lower-left shaders need a Y flip. */
static void
exec_load_frag_coord(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct softpipe_context *softpipe = state->exec->private_data;
   struct quad_header *quad = state->invocation_slot;
   const struct shader_info *fs_info = &softpipe->fs->nir->info;
   const struct sp_interp_coef *pc = quad->posCoef;
   const bool origin_lower_left = !fs_info->fs.origin_upper_left;
   const bool pixel_center_integer = fs_info->fs.pixel_center_integer;
   const float center = pixel_center_integer ? 0.0f : 0.5f;
   float *dst[4];
   const int n = MIN2(instr->def.num_components, 4);

   for (int c = 0; c < n; c++)
      dst[c] = (float *)nir_exec_def_storage(state, &instr->def, c);

   nir_exec_foreach_wave(w) {
      const float px = (float)quad->input.x0 + (w & 1);
      const float py = (float)quad->input.y0 + (w >> 1);
      /* Flip into lower-left window space when the shader requests it. */
      const float win_y = origin_lower_left ?
         (float)softpipe->framebuffer.height - 1.0f - py : py;
      const float x = px + center;
      const float y = win_y + center;
      const float v[4] = {
         x, y,
         pc->a0[2] + pc->dadx[2] * px + pc->dady[2] * py,
         pc->a0[3] + pc->dadx[3] * px + pc->dady[3] * py,
      };
      for (int c = 0; c < n; c++)
         dst[c][w] = v[c];
   }
}

/* Evaluate perspective/linear barycentric weights at the pixel center. */
static void
exec_load_barycentric_pixel(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct quad_header *quad = state->invocation_slot;
   float *dst_u = (float *)nir_exec_def_storage(state, &instr->def, 0);
   float *dst_v = (float *)nir_exec_def_storage(state, &instr->def, 1);

   nir_exec_foreach_wave(w) {
      float x = (float)quad->input.x0 + (w & 1) + 0.5f;
      float y = (float)quad->input.y0 + (w >> 1) + 0.5f;
      struct barycentric b = eval_barycentric(quad->posCoef, x, y);
      dst_u[w] = b.u;
      dst_v[w] = b.v;
   }
}

/* Evaluate barycentric weights at the pixel center plus a per-lane offset. */
static void
exec_load_barycentric_at_offset(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct quad_header *quad = state->invocation_slot;
   float *off_x = (float *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   float *off_y = (float *)nir_exec_def_storage(state, instr->src[0].ssa, 1);
   float *dst_u = (float *)nir_exec_def_storage(state, &instr->def, 0);
   float *dst_v = (float *)nir_exec_def_storage(state, &instr->def, 1);

   nir_exec_foreach_wave(w) {
      float x = (float)quad->input.x0 + (w & 1) + 0.5f + off_x[w];
      float y = (float)quad->input.y0 + (w >> 1) + 0.5f + off_y[w];
      struct barycentric b = eval_barycentric(quad->posCoef, x, y);
      dst_u[w] = b.u;
      dst_v[w] = b.v;
   }
}

/* Emit the three-component barycentric coords (third weight is 1 - u - v). */
static void
exec_load_barycentric_coord_pixel(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct quad_header *quad = state->invocation_slot;
   float *dst_u = (float *)nir_exec_def_storage(state, &instr->def, 0);
   float *dst_v = (float *)nir_exec_def_storage(state, &instr->def, 1);
   float *dst_w = (float *)nir_exec_def_storage(state, &instr->def, 2);

   nir_exec_foreach_wave(w) {
      float x = (float)quad->input.x0 + (w & 1) + 0.5f;
      float y = (float)quad->input.y0 + (w >> 1) + 0.5f;
      struct barycentric b = eval_barycentric(quad->posCoef, x, y);
      dst_u[w] = b.u;
      dst_v[w] = b.v;
      dst_w[w] = b.w;
   }
}

/* Collapse per-sample barycentric to the pixel center (softpipe is single-sample). */
static void
exec_load_barycentric_sample(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   exec_load_barycentric_pixel(state, b);
}

/* Interpolate a smooth/noperspective varying at the quad's integer pixel coords
 * (setup folds pixel_offset into a0, so +0.5 would double-apply it); perspective
 * coefficients are premultiplied by 1/w, so divide by the interpolated W. */
static void
exec_load_interpolated_input(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct quad_header *quad = state->invocation_slot;
   /* base == driver_location (src[1] is the array element offset); setup already
    * resolved interpolation, incl. flatshade for COLOR, into SP_INTERP_*. */
   int base = nir_intrinsic_base(instr) +
              *(int *)nir_exec_def_storage(state, instr->src[1].ssa, 0);
   struct softpipe_context *softpipe = state->exec->private_data;
   bool perspective =
      softpipe->setup_info.attrib[base].interp == SP_INTERP_PERSPECTIVE;
   /* Start channel within the slot (nonzero for ARB_enhanced_layouts component
    * packing and for split 64-bit inputs). */
   unsigned comp = nir_intrinsic_component(instr);

   for (int c = 0; c < instr->def.num_components; c++) {
      float *dst = (float *)nir_exec_def_storage(state, &instr->def, c);
      nir_exec_foreach_wave(w) {
         float x = (float)quad->input.x0 + (w & 1);
         float y = (float)quad->input.y0 + (w >> 1);
         float val = quad->coef[base].a0[comp + c] +
                     quad->coef[base].dadx[comp + c] * x +
                     quad->coef[base].dady[comp + c] * y;

         if (perspective) {
            float q = quad->posCoef->a0[3] +
                      quad->posCoef->dadx[3] * x +
                      quad->posCoef->dady[3] * y;
            val /= q;
         }
         dst[w] = val;
      }
   }
}

/* Broadcast a flat (non-interpolated) input; setup stores the constant
 * provoking-vertex value in coef.a0. */
static void
exec_load_input(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct quad_header *quad = state->invocation_slot;

   /* gl_FrontFacing arrives as a flat FACE input carrying the TGSI float face;
    * NIR wants a bool.  facing==0 is front. */
   if (nir_intrinsic_io_semantics(instr).location == VARYING_SLOT_FACE) {
      const uint32_t val = quad->input.facing ? 0u : ~0u;
      uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);
      nir_exec_foreach_wave(w)
         dst[w] = val;
      return;
   }

   int base = nir_intrinsic_base(instr) +
              *(int *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   /* Start channel within the slot (nonzero for ARB_enhanced_layouts component
    * packing and for the low/high halves of split 64-bit inputs). */
   unsigned comp = nir_intrinsic_component(instr);

   for (int c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(state, &instr->def, c);
      const uint32_t val = ((const uint32_t *)quad->coef[base].a0)[comp + c];
      nir_exec_foreach_wave(w)
         dst[w] = val;
   }
}

/* Write depth/stencil/color outputs.  Color uses the GLSL output location (not
 * driver_location) as the cbuf index, since gl_FragDepth/Stencil shift the base;
 * FRAG_RESULT_COLOR broadcasts to all cbufs, DATA0+n targets buffer n. */
static void
exec_store_output(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct quad_header *quad = state->invocation_slot;
   struct softpipe_context *softpipe = state->exec->private_data;
   nir_io_semantics sem = nir_intrinsic_io_semantics(instr);
   nir_def *src = instr->src[0].ssa;
   int offset = *(int *)nir_exec_def_storage(state, instr->src[1].ssa, 0);

   switch (sem.location) {
   case FRAG_RESULT_DEPTH:
      if (!softpipe->early_depth)
         store_depth(state, quad, src);
      break;
   case FRAG_RESULT_STENCIL:
      if (!softpipe->early_depth)
         store_stencil(state, quad, src);
      break;
   case FRAG_RESULT_COLOR:
      /* gl_FragColor: broadcast to every bound color buffer.  Always populate
       * at least color[0] -- with no color buffer bound (e.g. a depth-only
       * FBO) the fixed-function alpha test still reads the fragment alpha from
       * output.color[0], so the broadcast must not be skipped entirely. */
      store_color(state, quad, src, 0);
      for (unsigned cb = 1; cb < softpipe->framebuffer.nr_cbufs; cb++)
         store_color(state, quad, src, cb);
      break;
   default:
      /* FRAG_RESULT_DATA0 + n targets color buffer n.  dual_source_blend_index
       * is 1 only for the second output of dual-source blending (same
       * location), which softpipe reads as src1 from output.color[slot+1]
       * (sp_quad_blend.c); it is 0 for every other output, so this is a no-op
       * outside dual-source blending. */
      store_color(state, quad, src,
                  sem.location - FRAG_RESULT_DATA0 + offset +
                     sem.dual_source_blend_index);
      break;
   }
}

/* No per-draw setup: FS callbacks are bound at context create.  Kept as a
 * no-op to satisfy the variant interface (prepare/run/delete). */
static void
prepare(const struct sp_fragment_shader_variant *var)
{
}

/* Run the bound FS over one quad; returns whether any lane survives.  All four
 * lanes run (active_mask = full quad) so helper lanes keep quad-consistent
 * registers for derivatives; coverage stays in non_helper_mask. */
static unsigned
run(const struct sp_fragment_shader_variant *var, struct quad_header *quad)
{
   var->exec_state->invocation_slot = quad;

   nir_exec_mask_t coverage = quad->inout.mask;
   nir_exec_run(var->exec, var->exec_state, NIR_EXEC_LANE_FULL, coverage);

   /* Lanes killed by terminate/demote drop out of the quad. */
   quad->inout.mask = coverage & ~var->exec_state->cursor.kill_mask;
   return quad->inout.mask != 0;
}

/* Destroy the variant; nir_exec owns its state via ralloc, freeing both. */
static void
delete(struct sp_fragment_shader_variant *var)
{
   if (var->exec)
      nir_exec_destroy(var->exec);
   FREE(var);
}

/* Register the FS-only callbacks on the shared nir_cb at context create. */
void
sp_nir_init_fragment_funcs(struct softpipe_context *softpipe)
{
   softpipe->nir_cb.load_front_face = exec_load_front_face;
   softpipe->nir_cb.load_frag_coord = exec_load_frag_coord;
   softpipe->nir_cb.load_input = exec_load_input;
   softpipe->nir_cb.load_interpolated_input = exec_load_interpolated_input;
   softpipe->nir_cb.load_barycentric_pixel = exec_load_barycentric_pixel;
   softpipe->nir_cb.load_barycentric_at_offset = exec_load_barycentric_at_offset;
   softpipe->nir_cb.load_barycentric_coord_pixel = exec_load_barycentric_coord_pixel;
   softpipe->nir_cb.load_barycentric_sample = exec_load_barycentric_sample;
   /* Single-sample: centroid / per-sample barycentrics collapse to pixel center. */
   softpipe->nir_cb.load_barycentric_centroid = exec_load_barycentric_pixel;
   softpipe->nir_cb.load_barycentric_at_sample = exec_load_barycentric_pixel;
   softpipe->nir_cb.load_barycentric_coord_sample = exec_load_barycentric_coord_pixel;
   softpipe->nir_cb.store_output = exec_store_output;
}

/* Allocate an FS variant wired to the nir_exec run/delete hooks. */
struct sp_fragment_shader_variant *
sp_nir_create_fs_variant_exec(struct softpipe_context *softpipe)
{
   struct sp_fragment_shader_variant *var =
      CALLOC_STRUCT(sp_fragment_shader_variant);
   if (!var)
      return NULL;

   var->prepare = prepare;
   var->run = run;
   var->delete = delete;

   /* The rasterizer-facing FS input layout is derived from the bound NIR on
    * demand in softpipe_compute_vertex_info (no stored tgsi_shader_info). */

   return var;
}
