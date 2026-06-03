/*
 * Copyright 2007 VMware, Inc.
 * Copyright © 2026 yserrr <dlwognsdc610@naver.com>
 * SPDX-License-Identifier: MIT
 */

/**************************************************************************
 *
 * NIR-interpreter (nir_exec) vertex-shader backend for the draw module.
 *
 * Additive sibling of draw_vs_exec.c (the TGSI tgsi_exec backend): instead of
 * lowering NIR to TGSI and running tgsi_exec, it keeps the NIR and runs the
 * softpipe nir_exec interpreter.  Selected only when a NIR shader reaches a
 * non-LLVM draw (i.e. softpipe under SP_DBG_NIR_VS), leaving the TGSI and LLVM
 * paths untouched.
 *
 **************************************************************************/

#include "util/u_math.h"
#include "util/u_memory.h"
#include "pipe/p_shader_tokens.h"
#include "pipe/p_state.h"

#include "nir.h"
#include "nir/nir_to_tgsi_info.h"   /* nir_tgsi_scan_shader */
#include "compiler/nir/nir_exec.h"

#include "draw_private.h"
#include "draw_context.h"
#include "draw_vs.h"


struct nir_exec_vertex_shader {
   struct draw_vertex_shader base;
   nir_shader *nir;             /* owned clone, mutated by nir_exec_create */
   nir_exec *exec;
   nir_exec_state *state;
   nir_exec_callbacks cb;
   nir_exec_option opt;
};

/* Per-run context for the current <=4-vertex batch; lane w == vertex w. */
struct vs_invoc {
   const char *input;           /* lane-0 input bytes (vertex_header->data) */
   char *output;                /* lane-0 output bytes */
   unsigned input_stride;
   unsigned output_stride;
   const struct draw_buffer_info *constants;
   const struct tgsi_shader_info *info;
   unsigned num_lanes;          /* valid vertices in this batch (1..4) */
   bool clamp_vertex_color;
   int instance_id;
   int basevertex;
   int vertex_id[MAX_TGSI_VERTICES];
   int vertex_id_nobase[MAX_TGSI_VERTICES];
};

static inline const float (*vs_in(const struct vs_invoc *iv, unsigned w))[4]
{
   return (const float (*)[4])(iv->input + (size_t)w * iv->input_stride);
}
static inline float (*vs_out(const struct vs_invoc *iv, unsigned w))[4]
{
   return (float (*)[4])(iv->output + (size_t)w * iv->output_stride);
}

/* ---- VS-stage nir_exec callbacks (read draw's vertex data directly) ---- */

static void
exec_load_input(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct vs_invoc *iv = s->invocation_slot;
   const int base = nir_intrinsic_base(in) +
                    *(int *)nir_exec_def_storage(s, in->src[0].ssa, 0);
   for (unsigned c = 0; c < in->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(s, &in->def, c);
      nir_exec_foreach_wave(w)
         ((float *)dst)[w] = vs_in(iv, w < iv->num_lanes ? w : 0)[base][c];
   }
}

static void
exec_store_output(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct vs_invoc *iv = s->invocation_slot;
   nir_def *src = in->src[0].ssa;
   const int base = nir_intrinsic_base(in) +
                    *(int *)nir_exec_def_storage(s, in->src[1].ssa, 0);
   const enum tgsi_semantic name =
      base < (int)iv->info->num_outputs ? iv->info->output_semantic_name[base]
                                        : TGSI_SEMANTIC_GENERIC;
   const bool clamp = iv->clamp_vertex_color &&
                      (name == TGSI_SEMANTIC_COLOR || name == TGSI_SEMANTIC_BCOLOR);
   /* Honor the write mask + component offset: disjoint-wrmask stores to one
    * output must touch only their masked channels (a full overwrite clobbers a
    * sibling store).  Dest channel ch reads src channel ch - frac. */
   const unsigned wrmask = nir_intrinsic_write_mask(in);
   const unsigned frac = nir_intrinsic_component(in);
   for (unsigned ch = frac; ch < 4; ch++) {
      if (!(wrmask & (1u << ch)))
         continue;
      const float *sp = (const float *)nir_exec_def_storage(s, src, ch - frac);
      for (unsigned w = 0; w < iv->num_lanes; w++)
         vs_out(iv, w)[base][ch] = clamp ? SATURATE(sp[w]) : sp[w];
   }
}

/* Integer system values, broadcast to all lanes (vertex ids vary per lane). */
static void
exec_load_vertex_id(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct vs_invoc *iv = s->invocation_slot;
   uint32_t *dst = nir_exec_def_storage(s, &in->def, 0);
   nir_exec_foreach_wave(w)
      ((int *)dst)[w] = iv->vertex_id[w < iv->num_lanes ? w : 0];
}

static void
exec_load_vertex_id_zero_base(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct vs_invoc *iv = s->invocation_slot;
   uint32_t *dst = nir_exec_def_storage(s, &in->def, 0);
   nir_exec_foreach_wave(w)
      ((int *)dst)[w] = iv->vertex_id_nobase[w < iv->num_lanes ? w : 0];
}

static void
exec_load_base_vertex(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct vs_invoc *iv = s->invocation_slot;
   uint32_t *dst = nir_exec_def_storage(s, &in->def, 0);
   nir_exec_foreach_wave(w)
      ((int *)dst)[w] = iv->basevertex;
}

static void
exec_load_instance_id(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct vs_invoc *iv = s->invocation_slot;
   uint32_t *dst = nir_exec_def_storage(s, &in->def, 0);
   nir_exec_foreach_wave(w)
      ((int *)dst)[w] = iv->instance_id;
}

static void
exec_load_base_instance(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   uint32_t *dst = nir_exec_def_storage(s, &in->def, 0);
   nir_exec_foreach_wave(w)
      ((int *)dst)[w] = 0;
}

static void
exec_load_draw_id(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   uint32_t *dst = nir_exec_def_storage(s, &in->def, 0);
   nir_exec_foreach_wave(w)
      ((int *)dst)[w] = 0;
}

/* Constant/UBO reads from draw's constant buffers (vec4-laid-out).  offset is
 * a byte offset; component c is a float within the vec4. */
static void
exec_load_ubo(nir_exec_state *s, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *in = nir_instr_as_intrinsic(b->instr);
   struct vs_invoc *iv = s->invocation_slot;
   const unsigned block = *(uint32_t *)nir_exec_def_storage(s, in->src[0].ssa, 0);
   const float *buf = iv->constants ? (const float *)iv->constants[block].ptr : NULL;
   const unsigned words = iv->constants ? iv->constants[block].size / 4 : 0;
   /* The byte offset may be divergent (e.g. ubo[i] with a per-vertex index), so
    * read it per lane -- lane w selects [w], not lane 0. */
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
   struct vs_invoc *iv = s->invocation_slot;
   const float *buf = iv->constants ? (const float *)iv->constants[0].ptr : NULL;
   const unsigned words = iv->constants ? iv->constants[0].size / 4 : 0;
   const unsigned base = nir_intrinsic_base(in);
   /* Per-lane dynamic offset (uniform array indexed by a divergent value). */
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
prepare(struct draw_vertex_shader *shader,
                    struct draw_context *draw)
{
   /* Callbacks live in this shader's own table (passed to nir_exec_create),
    * so there is nothing to (re)bind per draw. */
}

static void
run_linear(struct draw_vertex_shader *shader,
                       const float (*input)[4],
                       float (*output)[4],
                       const struct draw_buffer_info *constants,
                       unsigned count,
                       unsigned input_stride,
                       unsigned output_stride,
                       const unsigned *fetch_elts)
{
   struct nir_exec_vertex_shader *vs = (struct nir_exec_vertex_shader *)shader;
   struct vs_invoc iv;

   iv.constants = constants;
   iv.info = &shader->info;
   iv.clamp_vertex_color = shader->draw->rasterizer->clamp_vertex_color;
   iv.instance_id = shader->draw->instance_id;
   iv.basevertex = shader->draw->pt.user.eltSize ? shader->draw->pt.user.eltBias
                                                 : shader->draw->start_index;
   iv.input_stride = input_stride;
   iv.output_stride = output_stride;
   vs->state->invocation_slot = &iv;

   for (unsigned i = 0; i < count; i += MAX_TGSI_VERTICES) {
      const unsigned max_v = MIN2(MAX_TGSI_VERTICES, count - i);
      iv.input = (const char *)input;
      iv.output = (char *)output;
      iv.num_lanes = max_v;
      for (unsigned j = 0; j < max_v; j++) {
         iv.vertex_id[j] = fetch_elts ? (int)fetch_elts[i + j]
                                      : (int)(i + j) + iv.basevertex;
         iv.vertex_id_nobase[j] = fetch_elts ? (int)fetch_elts[i + j] - iv.basevertex
                                             : (int)(i + j);
      }

      const nir_exec_mask_t m = (nir_exec_mask_t)((1u << max_v) - 1);
      nir_exec_run(vs->exec, vs->state, m, m);

      input = (const float (*)[4])((const char *)input + (size_t)input_stride * max_v);
      output = (float (*)[4])((char *)output + (size_t)output_stride * max_v);
   }
}

static void
delete(struct draw_vertex_shader *dvs)
{
   struct nir_exec_vertex_shader *vs = (struct nir_exec_vertex_shader *)dvs;
   if (vs->state)
      nir_exec_destroy_state(vs->state);
   if (vs->exec)
      nir_exec_destroy(vs->exec);
   if (vs->nir)
      ralloc_free(vs->nir);
   FREE(vs);
}

struct draw_vertex_shader *
draw_create_vs_nir_exec(struct draw_context *draw,
                        const struct pipe_shader_state *state)
{
   if (state->type != PIPE_SHADER_IR_NIR)
      return NULL;

   struct nir_exec_vertex_shader *vs = CALLOC_STRUCT(nir_exec_vertex_shader);
   if (!vs)
      return NULL;

   vs->base.state.type = PIPE_SHADER_IR_NIR;
   vs->nir = nir_shader_clone(NULL, state->ir.nir);
   if (!vs->nir) {
      FREE(vs);
      return NULL;
   }

   /* Shader info (num_inputs/outputs, output_semantic_*, uses_*) from NIR,
    * mirroring draw_vs_llvm.c — draw_vs.c reads this to find position/etc. */
   nir_tgsi_scan_shader(vs->nir, &vs->base.info, true);

   /* Resource callbacks (textures / images / SSBOs / atomics) come from the
    * driver's shared nir_exec table (softpipe->nir_cb), supplied via
    * draw_set_nir_exec_callbacks.  They recover the driver from private_data
    * and the stage from the shader info, so VERTEX resources resolve exactly
    * as the driver's FS/CS ones do.  Only the data-plane callbacks below are
    * draw's own, reading the per-batch vs_invoc from invocation_slot. */
   if (draw->vs.nir.cb)
      vs->cb = *draw->vs.nir.cb;
   vs->cb.load_input = exec_load_input;
   vs->cb.store_output = exec_store_output;
   vs->cb.load_vertex_id = exec_load_vertex_id;
   vs->cb.load_vertex_id_zero_base = exec_load_vertex_id_zero_base;
   vs->cb.load_base_vertex = exec_load_base_vertex;
   vs->cb.load_instance_id = exec_load_instance_id;
   vs->cb.load_base_instance = exec_load_base_instance;
   vs->cb.load_draw_id = exec_load_draw_id;
   vs->cb.load_ubo = exec_load_ubo;
   vs->cb.load_uniform = exec_load_uniform;

   vs->exec = nir_exec_create(vs->nir, &vs->cb, &vs->opt,
                              draw->vs.nir.private_data);
   if (!vs->exec)
      goto fail;
   vs->state = nir_exec_create_state(vs->exec);
   if (!vs->state)
      goto fail;

   vs->base.state.stream_output = state->stream_output;
   vs->base.draw = draw;
   vs->base.prepare = prepare;
   vs->base.run_linear = run_linear;
   vs->base.delete = delete;
   vs->base.create_variant = draw_vs_create_variant_generic;

   return &vs->base;

fail:
   delete(&vs->base);
   return NULL;
}
