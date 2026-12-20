/*
 * Copyright 2026 Matt Turner
 * SPDX-License-Identifier: MIT
 *
 * Antialiased (and antialiased stippled) lines for R6xx/R7xx.
 *
 * These chips have no antialiased line rasterization, so smooth lines
 * are drawn as triangles: a geometry shader expands each line segment
 * into a rectangle with half-pixel end caps and passes the distance from
 * the line's center and ends to the fragment shader, which turns them
 * into a coverage value and multiplies the color's alpha by it.  When
 * the line is stippled, the fragment shader also applies the stipple
 * pattern with a linear ramp across the stipple boundaries.
 *
 * The math follows zink's lower_line_smooth_gs/lower_line_stipple_gs and
 * nir_lower_aaline_fs, but works on lowered IO.
 */

#include "r600_nir_aaline.h"
#include "r600_pipe.h"

#include "nir_builder.h"
#include "nir_builtin_builder.h"

/* Window-space offset of a clip-space position from the viewport center. */
static nir_def *
viewport_map(nir_builder *b, nir_def *pos, nir_def *scale)
{
   nir_def *w_recip = nir_frcp(b, nir_channel(b, pos, 3));
   return nir_fmul(b, nir_fmul(b, nir_trim_vector(b, pos, 2), w_recip), scale);
}

static nir_io_semantics
slot_semantics(unsigned location)
{
   nir_io_semantics sem = {0};
   sem.location = location;
   sem.num_slots = 1;
   return sem;
}

bool
r600_aaline_gs_supports_outputs(uint64_t outputs_written)
{
   const uint64_t passed =
      VARYING_BIT_POS | VARYING_BIT_PSIZ | VARYING_BIT_FOGC |
      VARYING_BIT_CLIP_VERTEX | VARYING_BIT_CLIP_DIST0 | VARYING_BIT_CLIP_DIST1 |
      VARYING_BIT_COL0 | VARYING_BIT_COL1 | VARYING_BIT_BFC0 | VARYING_BIT_BFC1 |
      VARYING_BIT_PNTC | VARYING_BIT_EDGE |
      BITFIELD64_RANGE(VARYING_SLOT_TEX0, 8) |
      BITFIELD64_RANGE(VARYING_SLOT_VAR0, 32);
   const uint64_t reserved =
      BITFIELD64_BIT(R600_AALINE_COORD_SLOT) |
      BITFIELD64_BIT(R600_AALINE_STIPPLE_SLOT);

   return (outputs_written & VARYING_BIT_POS) &&
          !(outputs_written & ~passed) &&
          !(outputs_written & reserved);
}

nir_shader *
r600_create_aaline_gs(const nir_shader_compiler_options *options,
                      uint64_t outputs_written)
{
   nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_GEOMETRY,
                                                  options, "r600 aaline gs");
   nir_shader *nir = b.shader;

   nir->info.io_lowered = true;
   nir->info.gs.input_primitive = MESA_PRIM_LINES;
   nir->info.gs.output_primitive = MESA_PRIM_TRIANGLE_STRIP;
   nir->info.gs.vertices_in = 2;
   nir->info.gs.vertices_out = 8;
   nir->info.gs.invocations = 1;
   nir->info.gs.active_stream_mask = 1;

   /* The edge flag only matters for polygons. */
   outputs_written &= ~VARYING_BIT_EDGE;

   nir_def *in[2][64];
   unsigned slot[64];
   unsigned n = 0, pos_idx = 0;

   u_foreach_bit64(location, outputs_written) {
      if (location == VARYING_SLOT_POS)
         pos_idx = n;
      for (unsigned v = 0; v < 2; v++) {
         in[v][n] = nir_load_per_vertex_input(&b, 4, 32, nir_imm_int(&b, v),
                                              nir_imm_int(&b, 0),
                                              .base = n,
                                              .io_semantics = slot_semantics(location));
      }
      slot[n++] = location;
   }

   /* The window-space direction and length need w > 0 at both ends. Move an
    * end at or behind the camera along the line to where w is 1/10000 of the
    * other end's; the hardware clips the rest at the near plane. This
    * interpolates all attributes as floats, so it breaks integer varyings on
    * such lines.
    */
   nir_def *w[2] = {
      nir_channel(&b, in[0][pos_idx], 3), nir_channel(&b, in[1][pos_idx], 3),
   };
   nir_def *w_min = nir_fmul_imm(&b, nir_fmax(&b, w[0], w[1]), 1e-4);
   nir_def *behind[2], *t[2];
   for (unsigned v = 0; v < 2; v++) {
      behind[v] = nir_flt(&b, w[v], nir_fmin(&b, w_min, w[!v]));
      t[v] = nir_fdiv(&b, nir_fsub(&b, w_min, w[v]), nir_fsub(&b, w[!v], w[v]));
   }
   for (unsigned k = 0; k < n; k++) {
      nir_def *end[2] = { in[0][k], in[1][k] };
      for (unsigned v = 0; v < 2; v++) {
         nir_def *moved =
            nir_fadd(&b, end[v],
                     nir_fmul(&b, nir_fsub(&b, end[!v], end[v]), t[v]));
         in[v][k] = nir_bcsel(&b, behind[v], moved, end[v]);
      }
   }

   /* x, y: viewport scale; z: line width. */
   nir_def *consts =
      nir_load_ubo_vec4(&b, 4, 32, nir_imm_int(&b, R600_BUFFER_INFO_CONST_BUFFER),
                        nir_imm_int(&b, R600_UCP_SIZE / 16));
   nir_def *vp_scale = nir_trim_vector(&b, consts, 2);
   nir_def *width = nir_channel(&b, consts, 2);

   nir_def *prev = in[0][pos_idx];
   nir_def *curr = in[1][pos_idx];
   nir_def *prev_vp = viewport_map(&b, prev, vp_scale);
   nir_def *curr_vp = viewport_map(&b, curr, vp_scale);

   nir_def *half_width = nir_fadd_imm(&b, nir_fmul_imm(&b, width, 0.5), 0.5);

   const unsigned yx[2] = { 1, 0 };
   nir_def *vec = nir_fsub(&b, curr_vp, prev_vp);
   nir_def *len = nir_fast_length(&b, vec);
   nir_def *dir = nir_fmul(&b, vec, nir_frcp(&b, len));
   nir_def *half_length = nir_fadd_imm(&b, nir_fmul_imm(&b, len, 0.5), 0.5);

   nir_def *vp_scale_rcp = nir_frcp(&b, vp_scale);
   nir_def *tangent =
      nir_fmul(&b, nir_fmul(&b, nir_swizzle(&b, dir, yx, 2),
                            nir_imm_vec2(&b, 1.0, -1.0)),
               vp_scale_rcp);
   tangent = nir_fmul(&b, tangent, half_width);
   tangent = nir_pad_vector_imm_int(&b, tangent, 0, 4);
   dir = nir_fmul_imm(&b, nir_fmul(&b, dir, vp_scale_rcp), 0.5);
   dir = nir_pad_vector_imm_int(&b, dir, 0, 4);

   nir_def *offsets[8] = {
      nir_fsub(&b, tangent, dir),
      nir_fsub(&b, nir_fneg(&b, tangent), dir),
      tangent,
      nir_fneg(&b, tangent),
      tangent,
      nir_fneg(&b, tangent),
      nir_fadd(&b, tangent, dir),
      nir_fadd(&b, nir_fneg(&b, tangent), dir),
   };
   /* line_coord.z is the distance from the segment's midpoint along the
    * line: half_length at the outer cap vertices, len/2 at the endpoints.
    * Unlike zink, which sets it to 0 at the endpoints, this keeps it
    * linear along the strip so that the fragment shader's coverage is the
    * overlap of the segment with a one-pixel box, and abutting segments
    * add up to full coverage. */
   nir_def *line_coord[2] = {
      nir_vec4(&b, half_width, half_width, half_length, half_length),
      nir_vec4(&b, half_width, half_width, nir_fmul_imm(&b, len, 0.5), half_length),
   };
   static const float coord_sign[8][4] = {
      { -1, 1, -1, 1 }, { 1, 1, -1, 1 },
      { -1, 1, -1, 1 }, { 1, 1, -1, 1 },
      { -1, 1,  1, 1 }, { 1, 1,  1, 1 },
      { -1, 1,  1, 1 }, { 1, 1,  1, 1 },
   };

   /* The stipple counter starts at 0 at the first vertex of each segment
    * and counts window-space pixels along the line. */
   nir_def *stipple[2] = { nir_imm_float(&b, 0.0), len };

   for (unsigned i = 0; i < 8; i++) {
      unsigned v = i < 4 ? 0 : 1;

      for (unsigned k = 0; k < n; k++) {
         nir_def *value = in[v][k];
         if (k == pos_idx)
            value = nir_fadd(&b, value,
                             nir_fmul(&b, offsets[i], nir_channel(&b, value, 3)));
         nir_store_output(&b, value, nir_imm_int(&b, 0),
                          .base = k, .write_mask = 0xf,
                          .src_type = nir_type_float32,
                          .io_semantics = slot_semantics(slot[k]));
      }
      nir_store_output(&b,
                       nir_fmul(&b, line_coord[i >= 2 && i < 6],
                                nir_imm_vec4(&b, coord_sign[i][0], coord_sign[i][1],
                                             coord_sign[i][2], coord_sign[i][3])),
                       nir_imm_int(&b, 0),
                       .base = n, .write_mask = 0xf,
                       .src_type = nir_type_float32,
                       .io_semantics = slot_semantics(R600_AALINE_COORD_SLOT));
      nir_store_output(&b, stipple[v], nir_imm_int(&b, 0),
                       .base = n + 1, .write_mask = 0x1,
                       .src_type = nir_type_float32,
                       .io_semantics = slot_semantics(R600_AALINE_STIPPLE_SLOT));
      nir_emit_vertex(&b);
   }
   nir_end_primitive(&b);

   nir_shader_gather_info(nir, nir_shader_get_entrypoint(nir));
   return nir;
}

static unsigned
next_input_base(nir_shader *sh)
{
   unsigned base = 0;

   nir_foreach_shader_in_variable(var, sh)
      base = MAX2(base, var->data.driver_location +
                           glsl_count_attribute_slots(var->type, false));

   nir_foreach_function_impl(impl, sh) {
      nir_foreach_block(block, impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type != nir_instr_type_intrinsic)
               continue;
            nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
            if (intr->intrinsic != nir_intrinsic_load_input &&
                intr->intrinsic != nir_intrinsic_load_interpolated_input)
               continue;
            base = MAX2(base, nir_intrinsic_base(intr) +
                                 nir_intrinsic_io_semantics(intr).num_slots);
         }
      }
   }
   return base;
}

struct aaline_fs_state {
   unsigned coord_base;
   unsigned stipple_base;
   bool stipple;
   unsigned pattern;
   unsigned factor;
};

static nir_def *
aaline_coverage(nir_builder *b, const struct aaline_fs_state *s)
{
   nir_def *bary = nir_load_barycentric_pixel(b, 32,
                                              .interp_mode = INTERP_MODE_NOPERSPECTIVE);
   nir_def *lc = nir_load_interpolated_input(b, 4, 32, bary, nir_imm_int(b, 0),
                                             .base = s->coord_base,
                                             .io_semantics = slot_semantics(R600_AALINE_COORD_SLOT));

   /* lc.x: distance from the line's center, lc.y: half width,
    * lc.z: distance from the segment's midpoint, lc.w: half length. */
   nir_def *len = nir_fadd_imm(b, nir_fmul_imm(b, nir_channel(b, lc, 3), 2.0), -1.0);
   nir_def *across = nir_fsat(b, nir_fsub(b, nir_channel(b, lc, 1),
                                          nir_fabs(b, nir_channel(b, lc, 0))));
   nir_def *along = nir_fsat(b, nir_fsub(b, nir_channel(b, lc, 3),
                                         nir_fabs(b, nir_channel(b, lc, 2))));
   nir_def *max = len;

   if (s->stipple) {
      nir_def *counter =
         nir_load_interpolated_input(b, 1, 32, bary, nir_imm_int(b, 0),
                                     .base = s->stipple_base,
                                     .io_semantics = slot_semantics(R600_AALINE_STIPPLE_SLOT));
      nir_def *pos[2], *bit[2];
      for (unsigned i = 0; i < 2; i++) {
         /* (counter -/+ 0.5) / factor, modulo 16 truncating toward zero
          * like frem. */
         nir_def *p = nir_fmul_imm(b, nir_fadd_imm(b, counter, i ? 0.5 : -0.5),
                                   1.0 / s->factor);
         p = nir_fsub(b, p, nir_fmul_imm(b, nir_ftrunc(b, nir_fmul_imm(b, p, 1.0 / 16.0)),
                                         16.0));
         pos[i] = p;
         bit[i] = nir_i2f32(b, nir_iand_imm(b, nir_ishr(b, nir_imm_int(b, s->pattern),
                                                        nir_f2i32(b, p)), 1));
      }
      /* t = 1 - min((1 - fract(pos[0])) * factor, 1) */
      nir_def *t = nir_fsub_imm(b, 1.0,
                                nir_fmin(b, nir_fmul_imm(b, nir_fsub_imm(b, 1.0, nir_ffract(b, pos[0])),
                                                         s->factor),
                                         nir_imm_float(b, 1.0)));
      nir_def *cov = nir_fadd(b, bit[0], nir_fmul(b, t, nir_fsub(b, bit[1], bit[0])));
      max = nir_fmin(b, len, cov);
   }

   return nir_fmul(b, across, nir_fmin(b, along, max));
}

static bool
aaline_fs_instr(nir_builder *b, nir_intrinsic_instr *intr, void *data)
{
   const struct aaline_fs_state *s = data;

   /* Lines are always front-facing, but the winding of the triangles the
    * GS emits depends on the line's direction.  After nir_lower_io the
    * face is a load_input of VARYING_SLOT_FACE. */
   if ((intr->intrinsic == nir_intrinsic_load_input &&
        nir_intrinsic_io_semantics(intr).location == VARYING_SLOT_FACE) ||
       intr->intrinsic == nir_intrinsic_load_front_face) {
      b->cursor = nir_before_instr(&intr->instr);
      nir_def_replace(&intr->def,
                      nir_imm_intN_t(b, intr->def.bit_size == 1 ? 1 : -1,
                                     intr->def.bit_size));
      return true;
   }

   if (intr->intrinsic != nir_intrinsic_store_output)
      return false;

   nir_io_semantics sem = nir_intrinsic_io_semantics(intr);
   if (sem.location != FRAG_RESULT_COLOR && sem.location < FRAG_RESULT_DATA0)
      return false;

   unsigned component = nir_intrinsic_component(intr);
   unsigned mask = nir_intrinsic_write_mask(intr) << component;
   if (!(mask & BITFIELD_BIT(3)) || sem.dual_source_blend_index ||
       nir_alu_type_get_base_type(nir_intrinsic_src_type(intr)) != nir_type_float)
      return false;

   b->cursor = nir_before_instr(&intr->instr);
   nir_def *value = intr->src[0].ssa;
   unsigned alpha = 3 - component;
   nir_def *a = nir_fmul(b, nir_channel(b, value, alpha), aaline_coverage(b, s));
   nir_src_rewrite(&intr->src[0], nir_vector_insert_imm(b, value, a, alpha));
   return true;
}

bool
r600_lower_aaline_fs(nir_shader *sh, bool stipple, unsigned pattern,
                     unsigned factor)
{
   assert(sh->info.stage == MESA_SHADER_FRAGMENT);

   struct aaline_fs_state s = {
      .stipple = stipple,
      .pattern = pattern,
      .factor = factor,
   };
   s.coord_base = next_input_base(sh);
   s.stipple_base = s.coord_base + 1;
   sh->info.inputs_read |= BITFIELD64_BIT(R600_AALINE_COORD_SLOT);
   if (stipple)
      sh->info.inputs_read |= BITFIELD64_BIT(R600_AALINE_STIPPLE_SLOT);

   return nir_shader_intrinsics_pass(sh, aaline_fs_instr,
                                     nir_metadata_control_flow, &s);
}
