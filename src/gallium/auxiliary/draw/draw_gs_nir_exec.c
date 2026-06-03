/*
 * Copyright 2009 VMware, Inc.
 * Copyright © 2026 yserrr <dlwognsdc610@naver.com>
 * SPDX-License-Identifier: MIT
 */

/**************************************************************************
 *
 * NIR-interpreter (nir_exec) geometry-shader backend for the draw module.
 *
 * Additive sibling of the TGSI tgsi_exec GS path in draw_gs.c: instead of
 * lowering NIR to TGSI and running tgsi_exec_machine, it keeps the NIR and runs
 * the nir_exec interpreter.  Selected when a NIR GS reaches a non-LLVM draw
 * (softpipe under SP_DBG_NIR_GS), leaving the TGSI and LLVM paths untouched.
 * This lets softpipe run GS without lowering through nir_to_tgsi first.
 *
 * Execution model: GS is scalar per-invocation; with vector_length==1 the draw
 * front-end (gs_flush/draw_gs_should_flush) hands us exactly one input
 * primitive per run().  We run nir_exec once with a single active lane (lane 0)
 * and accumulate emitted vertices/primitives into a local staging area that
 * mirrors tgsi_exec's machine->Outputs / Primitives[] / PrimitiveOffsets[];
 * fetch_outputs then copies it out exactly as tgsi_fetch_gs_outputs does.
 *
 **************************************************************************/

#include "util/u_math.h"
#include "util/u_memory.h"
#include "pipe/p_shader_tokens.h"
#include "pipe/p_state.h"

#include "nir.h"
#include "compiler/nir/nir_exec.h"

#include "draw_private.h"
#include "draw_context.h"
#include "draw_gs.h"


struct nir_exec_geometry_shader {
   struct draw_geometry_shader base;   /* must stay first (generic draw_gs code) */
   nir_shader        *nir;             /* owned clone, mutated by nir_exec_create */
   nir_exec          *exec;
   nir_exec_state    *state;
   nir_exec_callbacks cb;
   nir_exec_option    opt;

   /* Per-run staging that replaces the shared tgsi_exec_machine arrays.
    * Sized once at create from primitive_boundary / num_outputs / streams. */
   float    *out;                                  /* Outputs[vert*num_outputs + slot][4] */
   unsigned  num_outputs;
   unsigned  out_vertex_offset;                    /* == OutputVertexOffset (in slots) */
   unsigned  prim_count[PIPE_MAX_VERTEX_STREAMS];  /* == OutputPrimCount */
   unsigned *prim_lengths[PIPE_MAX_VERTEX_STREAMS]; /* == Primitives[stream][] */
   unsigned *prim_offsets[PIPE_MAX_VERTEX_STREAMS]; /* == PrimitiveOffsets[stream][] */
   unsigned  max_prims;                            /* primitive_boundary */
};

/* Per-run invocation context hung on state->invocation_slot. */
struct gs_invoc {
   struct nir_exec_geometry_shader *gs;
   const float (*input)[4];     /* draw VS-output verts, flat [vert*stride] */
   unsigned     input_vertex_stride;
   unsigned     indices[6];     /* input vertex indices for this primitive */
   unsigned     num_in_vertices;
   const struct tgsi_shader_info *input_info;  /* VS info, for GS<-VS slot map */
   int          prim_id;        /* gl_PrimitiveIDIn */
   int          invocation_id;  /* gl_InvocationID */
   const struct draw_buffer_info *constants;

   /* Current output vertex being assembled.  nir_lower_io lowers GS output
    * writes to plain store_output (no vertex index); the writes target the
    * "current" emit vertex, which emit_vertex_with_counter then commits at the
    * index carried in its first source.  We stage the in-progress vertex here
    * and copy it into gs->out[index] on emit. */
   float        cur_vertex[PIPE_MAX_SHADER_OUTPUTS][4];
};

static inline struct nir_exec_geometry_shader *
gs_of(const struct gs_invoc *iv) { return iv->gs; }

/* Map a GS input (semantic,index) onto the producing VS/prev-stage output slot.
 * Local copy of draw_gs.c's static draw_gs_get_input_index. */
static inline int
gs_input_index(int semantic, int index,
               const struct tgsi_shader_info *input_info)
{
   for (int i = 0; i < PIPE_MAX_SHADER_OUTPUTS; i++) {
      if (input_info->output_semantic_name[i] == semantic &&
          input_info->output_semantic_index[i] == index)
         return i;
   }
   return -1;
}


/* ---- input loads (gl_in[i]) ---- */

static void
exec_load_per_vertex_input(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct gs_invoc *iv = s->invocation_slot;
   /* src[0] = input vertex index (gl_in index); src[1] = element offset. */
   const unsigned vtx = *(uint32_t *)nir_exec_def_storage(s, in->src[0].ssa, 0);
   const int base = nir_intrinsic_base(in) +
                    *(int *)nir_exec_def_storage(s, in->src[1].ssa, 0);
   const unsigned v = vtx < iv->num_in_vertices ? vtx : 0;
   const enum tgsi_semantic name =
      base < (int)iv->gs->base.info.num_inputs
         ? iv->gs->base.info.input_semantic_name[base] : TGSI_SEMANTIC_GENERIC;

   /* gl_PrimitiveIDIn arrives as a regular input slot whose value is the
    * primitive index, not vertex data (mirrors tgsi_fetch_gs_input). */
   if (name == TGSI_SEMANTIC_PRIMID) {
      for (unsigned c = 0; c < in->def.num_components; c++) {
         uint32_t *dst = nir_exec_def_storage(s, &in->def, c);
         nir_exec_foreach_wave(w)
            ((int *)dst)[w] = iv->prim_id;
      }
      return;
   }

   const int vs_slot = gs_input_index(
      iv->gs->base.info.input_semantic_name[base],
      iv->gs->base.info.input_semantic_index[base], iv->input_info);
   const float (*vin)[4] = (const float (*)[4])
      ((const char *)iv->input + iv->indices[v] * iv->input_vertex_stride);

   for (unsigned c = 0; c < in->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(s, &in->def, c);
      const float val = vs_slot < 0 ? 0.0f : vin[vs_slot][c];
      nir_exec_foreach_wave(w)
         ((float *)dst)[w] = val;
   }
}

/* Non-arrayed GS input (rare); route via the per-vertex path at vertex 0. */
static void
exec_load_input(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   /* Treat as gl_in[0] of the corresponding slot. */
   exec_load_per_vertex_input(s, b);
}


/* ---- emit / output ---- */

/* GS output write (store_output after nir_lower_io, or store_per_vertex_output)
 * targets the CURRENT emit vertex; stage it in cur_vertex[] and let
 * emit_vertex_with_counter commit it at its vertex index. */
static void
exec_store_output(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct gs_invoc *iv = s->invocation_slot;
   struct nir_exec_geometry_shader *gs = gs_of(iv);
   if (!(s->cursor.exec_mask & 1u))
      return;
   nir_def *src = in->src[0].ssa;
   const int base = nir_intrinsic_base(in);
   if (base < 0 || base >= (int)gs->num_outputs)
      return;
   const unsigned write_mask = nir_intrinsic_write_mask(in);
   for (unsigned c = 0; c < src->num_components && c < 4; c++) {
      if (!(write_mask & (1u << c)))
         continue;
      iv->cur_vertex[base][c] = ((float *)nir_exec_def_storage(s, src, c))[0];
   }
}


/* emit_vertex_with_counter: src[0]=vertex count (pre-increment), STREAM_ID.
 * Mirror tgsi_exec emit_vertex: stamp the prim's offset on its first vertex,
 * advance OutputVertexOffset, bump the prim's vertex count.  For a POINTS
 * output topology there is no EndPrimitive, so each emitted vertex is its own
 * single-vertex primitive (matches the GL spec: EndPrimitive is a no-op for
 * points and nir_lower_gs_intrinsics counts each vertex as a primitive). */
static void
exec_emit_vertex_with_counter(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct gs_invoc *iv = s->invocation_slot;
   struct nir_exec_geometry_shader *gs = gs_of(iv);
   if (!(s->cursor.exec_mask & 1u))
      return;
   const unsigned stream = nir_intrinsic_stream_id(in);
   if (stream >= gs->base.num_vertex_streams)
      return;
   const bool points = gs->base.output_primitive == MESA_PRIM_POINTS;
   unsigned prim = gs->prim_count[stream];
   if (prim >= gs->max_prims)
      return;
   if (gs->prim_lengths[stream][prim] >= gs->base.max_output_vertices)
      return;
   /* Commit the staged current vertex at the next sequential staging slot.
    * out_vertex_offset is a per-run monotonic emit counter (in output slots)
    * that, unlike the NIR vertex counter (src[0]), never rewinds for
    * overwrite_incomplete -- so primitives split by EndPrimitive land at
    * distinct, non-overlapping offsets.  out_voff is large enough because the
    * staging buffer is sized primitive_boundary * num_outputs vertices. */
   const unsigned voff = gs->out_vertex_offset;
   if (voff / gs->num_outputs < gs->max_prims) {
      float *vout = &gs->out[(size_t)voff * 4];
      for (unsigned slot = 0; slot < gs->num_outputs; slot++)
         for (unsigned c = 0; c < 4; c++)
            vout[slot * 4 + c] = iv->cur_vertex[slot][c];
   }
   if (gs->prim_lengths[stream][prim] == 0)
      gs->prim_offsets[stream][prim] = voff;
   gs->out_vertex_offset += gs->num_outputs;
   gs->prim_lengths[stream][prim]++;
   /* Points: close the single-vertex primitive immediately. */
   if (points) {
      gs->prim_count[stream]++;
      if (gs->prim_count[stream] < gs->max_prims)
         gs->prim_lengths[stream][gs->prim_count[stream]] = 0;
   }
}

/* end_primitive_with_counter: close the current primitive on this stream. */
static void
exec_end_primitive_with_counter(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct gs_invoc *iv = s->invocation_slot;
   struct nir_exec_geometry_shader *gs = gs_of(iv);
   if (!(s->cursor.exec_mask & 1u))
      return;
   const unsigned stream = nir_intrinsic_stream_id(in);
   if (stream >= gs->base.num_vertex_streams)
      return;
   /* Only close a non-empty primitive (matches tgsi_exec emit_primitive). */
   if (gs->prim_lengths[stream][gs->prim_count[stream]] == 0)
      return;
   gs->prim_count[stream]++;
   if (gs->prim_count[stream] < gs->max_prims)
      gs->prim_lengths[stream][gs->prim_count[stream]] = 0;
}

/* set_vertex_and_primitive_count: terminal totals (per stream).  The GLSL
 * spec auto-closes a trailing primitive, which nir_lower_gs_intrinsics already
 * emits via a final end_primitive; nothing extra needed here beyond recording
 * the count for run() to return. */
static void
exec_set_vertex_and_primitive_count(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct gs_invoc *iv = s->invocation_slot;
   struct nir_exec_geometry_shader *gs = gs_of(iv);
   if (!(s->cursor.exec_mask & 1u))
      return;
   const unsigned stream = nir_intrinsic_stream_id(in);
   if (stream >= gs->base.num_vertex_streams)
      return;
   /* TGSI conditional_emit_primitive equivalent (tgsi_exec.c:1882-1890): close a
    * trailing OPEN primitive (vertices emitted but no explicit EndPrimitive) by
    * bumping prim_count once if the current prim is non-empty.  Do NOT import
    * the NIR src[1] count: nir_lower_gs_intrinsics(overwrite_incomplete) trims
    * degenerate strips and rewinds vertex indices, a model incompatible with our
    * monotonic emit/end staging of prim_lengths[]/prim_offsets[].  Keeping all
    * primitives (including degenerate ones) matches TGSI -- downstream
    * u_decomposed_prims_for_vertices drops sub-minimal strips to 0 output prims. */
   if (gs->prim_count[stream] < gs->max_prims &&
       gs->prim_lengths[stream][gs->prim_count[stream]] != 0)
      gs->prim_count[stream]++;
}


/* ---- system values ---- */

static void
exec_load_primitive_id(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct gs_invoc *iv = s->invocation_slot;
   uint32_t *dst = nir_exec_def_storage(s, &in->def, 0);
   nir_exec_foreach_wave(w)
      ((int *)dst)[w] = iv->prim_id;
}

static void
exec_load_invocation_id(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct gs_invoc *iv = s->invocation_slot;
   uint32_t *dst = nir_exec_def_storage(s, &in->def, 0);
   nir_exec_foreach_wave(w)
      ((int *)dst)[w] = iv->invocation_id;
}


/* ---- constants / UBO ---- */

static void
exec_load_ubo(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct gs_invoc *iv = s->invocation_slot;
   const unsigned block = *(uint32_t *)nir_exec_def_storage(s, in->src[0].ssa, 0);
   const float *buf = iv->constants ? (const float *)iv->constants[block].ptr : NULL;
   const unsigned words = iv->constants ? iv->constants[block].size / 4 : 0;
   const uint32_t *boff = (const uint32_t *)nir_exec_def_storage(s, in->src[1].ssa, 0);
   for (unsigned c = 0; c < in->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(s, &in->def, c);
      nir_exec_foreach_wave(w) {
         const unsigned off = boff[w] / 4 + c;
         ((float *)dst)[w] = (buf && off < words) ? buf[off] : 0.0f;
      }
   }
}

static void
exec_load_uniform(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct gs_invoc *iv = s->invocation_slot;
   const float *buf = iv->constants ? (const float *)iv->constants[0].ptr : NULL;
   const unsigned words = iv->constants ? iv->constants[0].size / 4 : 0;
   const unsigned base = nir_intrinsic_base(in);
   const uint32_t *uoff = (const uint32_t *)nir_exec_def_storage(s, in->src[0].ssa, 0);
   for (unsigned c = 0; c < in->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(s, &in->def, c);
      nir_exec_foreach_wave(w) {
         const unsigned off = base / 4 + uoff[w] / 4 + c;
         ((float *)dst)[w] = (buf && off < words) ? buf[off] : 0.0f;
      }
   }
}


/* ---- vtable ---- */

static void
gs_prepare(struct draw_geometry_shader *shader,
               const struct draw_buffer_info *constants)
{
   /* draw_geometry_shader_run calls prepare() once with the GS-stage constant
    * buffers before the per-primitive run loop; stash them so exec_load_ubo /
    * exec_load_uniform can read them (mirrors the VS backend's iv.constants). */
   struct nir_exec_geometry_shader *gs =
      (struct nir_exec_geometry_shader *)shader;
   struct gs_invoc *iv = gs->state->invocation_slot;
   iv->constants = constants;
}

/* Reset the staging counters at the start of each input primitive's run. */
static void
gs_reset(struct nir_exec_geometry_shader *gs)
{
   gs->out_vertex_offset = 0;
   for (unsigned i = 0; i < gs->base.num_vertex_streams; i++) {
      gs->prim_count[i] = 0;
      gs->prim_lengths[i][0] = 0;
   }
}

/* Stash the input primitive's vertex indices + pointers for lazy reads. */
static void
gs_fetch_inputs(struct draw_geometry_shader *shader,
                    unsigned *indices, unsigned num_vertices,
                    unsigned prim_idx)
{
   struct nir_exec_geometry_shader *gs =
      (struct nir_exec_geometry_shader *)shader;
   struct gs_invoc *iv = gs->state->invocation_slot;
   (void)prim_idx;
   iv->num_in_vertices = MIN2(num_vertices, 6);
   for (unsigned i = 0; i < iv->num_in_vertices; i++)
      iv->indices[i] = indices[i];
   iv->input = shader->input;
   iv->input_vertex_stride = shader->input_vertex_stride;
   iv->input_info = shader->input_info;
   iv->prim_id = shader->in_prim_idx;
}

static void
gs_run(struct draw_geometry_shader *shader,
           unsigned input_primitives, unsigned *out_prims)
{
   struct nir_exec_geometry_shader *gs =
      (struct nir_exec_geometry_shader *)shader;
   struct gs_invoc *iv = gs->state->invocation_slot;

   /* vector_length == 1: exactly one input primitive per run. */
   (void)input_primitives;
   iv->invocation_id = shader->invocation_id;

   gs_reset(gs);
   nir_exec_run(gs->exec, gs->state, 1u, 1u);

   for (unsigned i = 0; i < shader->num_vertex_streams; i++)
      out_prims[i] = gs->prim_count[i];
}

/* Copy the staged Outputs/Primitives into shader->stream[stream].tmp_output,
 * exactly as tgsi_fetch_gs_outputs marshals from the tgsi_exec machine. */
static void
gs_fetch_outputs(struct draw_geometry_shader *shader,
                     unsigned stream, unsigned num_primitives,
                     float (**p_output)[4])
{
   struct nir_exec_geometry_shader *gs =
      (struct nir_exec_geometry_shader *)shader;
   float (*output)[4] = *p_output;

   for (unsigned prim_idx = 0; prim_idx < num_primitives; ++prim_idx) {
      const unsigned num_verts = gs->prim_lengths[stream][prim_idx];
      const unsigned prim_offset = gs->prim_offsets[stream][prim_idx];
      shader->stream[stream].primitive_lengths[prim_idx +
         shader->stream[stream].emitted_primitives] = num_verts;
      shader->stream[stream].emitted_vertices += num_verts;

      for (unsigned j = 0; j < num_verts; j++) {
         const unsigned idx = prim_offset + j * shader->info.num_outputs;
         for (unsigned slot = 0; slot < shader->info.num_outputs; slot++) {
            const float *src = &gs->out[(idx + slot) * 4];
            output[slot][0] = src[0];
            output[slot][1] = src[1];
            output[slot][2] = src[2];
            output[slot][3] = src[3];
         }
         output = (float (*)[4])((char *)output + shader->vertex_size);
      }
   }
   *p_output = output;
   shader->stream[stream].emitted_primitives += num_primitives;
}


struct draw_geometry_shader *
draw_gs_nir_exec_alloc(void)
{
   struct nir_exec_geometry_shader *gs =
      CALLOC_STRUCT(nir_exec_geometry_shader);
   return gs ? &gs->base : NULL;
}

bool
draw_gs_nir_exec_create(struct draw_context *draw,
                        struct draw_geometry_shader *base,
                        const struct pipe_shader_state *state)
{
   if (state->type != PIPE_SHADER_IR_NIR)
      return false;

   struct nir_exec_geometry_shader *gs =
      (struct nir_exec_geometry_shader *)base;
   /* base is embedded as the first member; draw_gs_nir_exec_alloc allocated a
    * nir_exec_geometry_shader for the NIR path. */

   gs->nir = nir_shader_clone(NULL, state->ir.nir);
   if (!gs->nir)
      return false;

   gs->num_outputs = base->info.num_outputs;
   gs->max_prims = base->primitive_boundary;

   /* Staging Outputs[] sized for the worst case (all emitted into one stream):
    * primitive_boundary vertices * num_outputs slots * vec4. */
   const size_t out_floats =
      (size_t)gs->max_prims * MAX2(gs->num_outputs, 1u) * 4;
   gs->out = CALLOC(out_floats, sizeof(float));
   if (!gs->out)
      return false;

   for (unsigned i = 0; i < base->num_vertex_streams; i++) {
      gs->prim_lengths[i] = CALLOC(gs->max_prims, sizeof(unsigned));
      gs->prim_offsets[i] = CALLOC(gs->max_prims, sizeof(unsigned));
      if (!gs->prim_lengths[i] || !gs->prim_offsets[i])
         return false;
   }

   /* Resource callbacks (textures / images / SSBOs / atomics) come from the
    * driver's shared nir_exec table (softpipe->nir_cb), supplied via
    * draw_set_nir_exec_callbacks.  They recover the driver from private_data
    * and the stage (GEOMETRY) from the shader info, so GS resources resolve
    * exactly as the driver's FS/CS ones do.  Only the data-plane callbacks
    * below (input / emit / sysvals / draw-managed constants) are draw's own. */
   if (draw->gs.nir.cb)
      gs->cb = *draw->gs.nir.cb;
   gs->cb.load_per_vertex_input = exec_load_per_vertex_input;
   gs->cb.load_input = exec_load_input;
   gs->cb.store_per_vertex_output = exec_store_output;
   gs->cb.store_output = exec_store_output;
   gs->cb.emit_vertex_with_counter = exec_emit_vertex_with_counter;
   gs->cb.end_primitive_with_counter = exec_end_primitive_with_counter;
   gs->cb.set_vertex_and_primitive_count = exec_set_vertex_and_primitive_count;
   gs->cb.load_primitive_id = exec_load_primitive_id;
   gs->cb.load_invocation_id = exec_load_invocation_id;
   gs->cb.load_ubo = exec_load_ubo;
   gs->cb.load_uniform = exec_load_uniform;

   gs->exec = nir_exec_create(gs->nir, &gs->cb, &gs->opt,
                              draw->gs.nir.private_data);
   if (!gs->exec)
      return false;

   gs->state = nir_exec_create_state(gs->exec);
   if (!gs->state)
      return false;

   /* Hang a persistent gs_invoc on the exec state (lives as long as the GS). */
   struct gs_invoc *iv = CALLOC_STRUCT(gs_invoc);
   if (!iv)
      return false;
   iv->gs = gs;
   gs->state->invocation_slot = iv;

   base->fetch_inputs = gs_fetch_inputs;
   base->fetch_outputs = gs_fetch_outputs;
   base->prepare = gs_prepare;
   base->run = gs_run;
   return true;
}

void
draw_gs_nir_exec_delete(struct draw_geometry_shader *base)
{
   struct nir_exec_geometry_shader *gs =
      (struct nir_exec_geometry_shader *)base;
   if (gs->state) {
      FREE(gs->state->invocation_slot);
      nir_exec_destroy_state(gs->state);
   }
   if (gs->exec)
      nir_exec_destroy(gs->exec);
   if (gs->nir)
      ralloc_free(gs->nir);
   for (unsigned i = 0; i < base->num_vertex_streams; i++) {
      FREE(gs->prim_lengths[i]);
      FREE(gs->prim_offsets[i]);
   }
   FREE(gs->out);
}
