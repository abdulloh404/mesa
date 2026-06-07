/*
 * Copyright © 2016 Broadcom
 * Copyright © 2026 yserrr <dlwognsdc610@naver.com>
 * SPDX-License-Identifier: MIT
 */

/**
 * @file
 *
 * NIR interpreter for software drivers.
 *
 * Execution is 4-wide to model a fragment quad. Helper lanes preserve values
 * needed by derivatives, while side effects are restricted by exec_mask.
 *
 * Control-flow state is kept in nir_exec_state to support barrier resume.
 */

#ifndef _NIR_EXEC_H
#define _NIR_EXEC_H

#include "nir.h"
#include "nir_constant_expressions.h"
#include "nir_exec_alu.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NIR_EXEC_WAVESIZE     4
#define NIR_EXEC_NUM_CHANNELS 4
#define NIR_EXEC_LANE_FULL    0b1111

#define nir_exec_foreach_wave(w) \
   for (int w = 0; w < NIR_EXEC_WAVESIZE; w++)

/* Iterate lanes enabled in `mask`; the trailing else attaches the caller's
 * loop body and guards against a dangling else. */
#define nir_exec_foreach_active(w, mask)       \
   for (int w = 0; w < NIR_EXEC_WAVESIZE; w++) \
      if (!((mask) & (1u << (w))))             \
         continue;                             \
      else

typedef struct nir_exec_state nir_exec_state;
typedef struct nir_exec nir_exec;

typedef uint8_t nir_exec_mask_t;

/* Executor instruction handlers.
 *
 * Handlers are resolved once after CFG finalization.  Each handler receives the
 * per-invocation state and the base nir_instr, then casts it as needed.
 */
typedef void (*nir_exec_instr_fn)(nir_exec_state *state, nir_instr *instr);

typedef nir_exec_instr_fn nir_exec_intrinsic_cb;
typedef nir_exec_instr_fn nir_exec_tex_cb;

/* Driver-provided handlers for operations that need external state. */
typedef struct nir_exec_callbacks {
   /* Unit tests */
   nir_exec_intrinsic_cb unit_test_uniform_input;
   nir_exec_intrinsic_cb unit_test_divergent_input;
   nir_exec_intrinsic_cb unit_test_assert_eq;
   nir_exec_intrinsic_cb unit_test_store_outputs;

   /* Loads */
   nir_exec_intrinsic_cb load_ubo;
   nir_exec_intrinsic_cb load_ssbo;
   nir_exec_intrinsic_cb load_uniform;
   nir_exec_intrinsic_cb load_deref;
   nir_exec_intrinsic_cb load_output;
   nir_exec_intrinsic_cb load_front_face;
   nir_exec_intrinsic_cb load_frag_coord;
   nir_exec_intrinsic_cb load_constant;
   nir_exec_intrinsic_cb load_per_primitive_input;
   nir_exec_intrinsic_cb load_per_vertex_output;
   nir_exec_intrinsic_cb load_vertex_id;
   nir_exec_intrinsic_cb load_vertex_id_zero_base;
   nir_exec_intrinsic_cb load_instance_id;
   nir_exec_intrinsic_cb load_base_instance;
   nir_exec_intrinsic_cb load_draw_id;
   nir_exec_intrinsic_cb load_input_vertex;
   nir_exec_intrinsic_cb load_barycentric_sample;
   nir_exec_intrinsic_cb load_barycentric_at_sample;
   nir_exec_intrinsic_cb load_frag_size;
   nir_exec_intrinsic_cb load_base_workgroup_id;
   nir_exec_intrinsic_cb load_num_workgroups;
   nir_exec_intrinsic_cb load_base_vertex;
   nir_exec_intrinsic_cb load_point_coord;
   nir_exec_intrinsic_cb load_sample_id;
   nir_exec_intrinsic_cb load_sample_pos;
   nir_exec_intrinsic_cb load_sample_mask_in;

   /* Compute system values */
   nir_exec_intrinsic_cb load_local_invocation_id;
   nir_exec_intrinsic_cb load_local_invocation_index;
   nir_exec_intrinsic_cb load_global_invocation_id;
   nir_exec_intrinsic_cb load_workgroup_id;
   nir_exec_intrinsic_cb load_workgroup_size;

   /* Compute shared memory */
   nir_exec_intrinsic_cb load_shared;
   nir_exec_intrinsic_cb store_shared;
   nir_exec_intrinsic_cb shared_atomic;
   nir_exec_intrinsic_cb shared_atomic_swap;

   /* Barycentrics */
   nir_exec_intrinsic_cb load_barycentric_pixel;
   nir_exec_intrinsic_cb load_barycentric_at_offset;
   nir_exec_intrinsic_cb load_barycentric_centroid;
   nir_exec_intrinsic_cb load_barycentric_coord_pixel;
   nir_exec_intrinsic_cb load_barycentric_coord_sample;

   /* Stores */
   nir_exec_intrinsic_cb store_deref;
   nir_exec_intrinsic_cb store_output;
   nir_exec_intrinsic_cb store_ssbo;
   nir_exec_intrinsic_cb store_per_vertex_output;

   /* Input loads */
   nir_exec_intrinsic_cb load_input;
   nir_exec_intrinsic_cb load_interpolated_input;
   nir_exec_intrinsic_cb load_per_vertex_input;

   /* Geometry shader emission. */
   nir_exec_intrinsic_cb emit_vertex_with_counter;
   nir_exec_intrinsic_cb end_primitive_with_counter;
   nir_exec_intrinsic_cb set_vertex_and_primitive_count;
   nir_exec_intrinsic_cb load_primitive_id;
   nir_exec_intrinsic_cb load_invocation_id;

   /* SSBO atomics */
   nir_exec_intrinsic_cb ssbo_atomic;
   nir_exec_intrinsic_cb ssbo_atomic_swap;
   nir_exec_intrinsic_cb get_ssbo_size;

   /* Images */
   nir_exec_intrinsic_cb image_load;
   nir_exec_intrinsic_cb image_store;
   nir_exec_intrinsic_cb image_size;
   nir_exec_intrinsic_cb image_samples;
   nir_exec_intrinsic_cb image_atomic;
   nir_exec_intrinsic_cb image_atomic_swap;

   /* Bindless images */
   nir_exec_intrinsic_cb bindless_image_load;
   nir_exec_intrinsic_cb bindless_image_store;
   nir_exec_intrinsic_cb bindless_image_size;
   nir_exec_intrinsic_cb bindless_image_samples;
   nir_exec_intrinsic_cb bindless_image_atomic;
   nir_exec_intrinsic_cb bindless_image_atomic_swap;

   /* Textures */
   nir_exec_tex_cb tex;
   nir_exec_tex_cb txb;
   nir_exec_tex_cb txl;
   nir_exec_tex_cb txd;
   nir_exec_tex_cb tg4;
   nir_exec_tex_cb txf;
   nir_exec_tex_cb tex_sample;
   nir_exec_tex_cb txf_ms;
   nir_exec_tex_cb txs;
   nir_exec_tex_cb query_levels;
   nir_exec_tex_cb lod;
   nir_exec_tex_cb texture_samples;
} nir_exec_callbacks;

typedef enum {
   NIR_EXEC_STATUS_CONTINUE = 0,
   NIR_EXEC_STATUS_HALT,
   /* Execution stopped at a barrier and can be resumed by nir_exec_resume(). */
   NIR_EXEC_STATUS_BARRIER,
} nir_exec_status;

typedef struct nir_exec_op {
   nir_exec_instr_fn handler;
   nir_instr *instr;
   /* Baked-offset pointer for storage-native per-component ALU. */
   const uint32_t *alu_off;
} nir_exec_op;

/* Persistent execution position and lane masks.
 * exec_mask is derived from structured-control masks and kill state:
 * exec_mask = cond_mask & loop_mask & cont_mask & ~kill_mask
 * current_non_helper_mask tracks lanes allowed to commit side effects.
 */
typedef struct nir_exec_cursor {
   /* Current position */
   nir_cf_node *current_cf_node;
   nir_block *current_block;
   nir_exec_op *current_op;

   /* Active lane masks */
   nir_exec_mask_t exec_mask;
   nir_exec_mask_t cond_mask;
   nir_exec_mask_t loop_mask;
   nir_exec_mask_t cont_mask;
   nir_exec_mask_t kill_mask;

   nir_exec_mask_t current_non_helper_mask;

   /* Structured-control stacks */
   nir_exec_mask_t *cond_stack;
   nir_exec_mask_t *loop_stack;
   nir_exec_mask_t *cont_stack;

   /* loop_stack and cont_stack share the same depth. */
   int cond_sp;
   int loop_sp;
} nir_exec_cursor;

/* Shared executor object. Per-invocation state lives in nir_exec_state. */
typedef struct nir_exec {
   uint32_t *ssa;
   unsigned storage_size;
   /* Maximum CFG nesting; used to size per-state cursor stacks. */
   unsigned max_nesting;
   /* Predecoded per-block operation stream.  Each entry stores the op handler,
    * the source NIR instruction, and fast-path metadata such as baked
    * ALU offsets.  A NULL handler marks the end of a block. */
   nir_exec_op *ops;
   nir_exec_op **block_ops;
   /* Baked storage word-offsets for per-component ALU, so the evaluator
    * skips the address computation. */
   uint32_t *alu_offset;
   nir_shader *s;
   nir_function_impl *impl;
   nir_exec_callbacks *callbacks;
   /* Opaque driver context passed to callbacks. */
   void *private_data;
} nir_exec;

/* Per-invocation execution state. Kept across barrier stops so execution can
 * resume from the saved cursor.
 */
struct nir_exec_state {
   uint32_t *storage;
   nir_exec *exec;
   nir_exec_cursor cursor;
   nir_exec_status status;
   /* Opaque per-invocation data passed to callbacks. */
   void *invocation_data;
};

nir_exec *
nir_exec_create(nir_shader *s,
                nir_exec_callbacks *callbacks,
                void *private_data);

void nir_exec_destroy(nir_exec *exec);

nir_exec_state *
nir_exec_create_state(nir_exec *exec);

void
nir_exec_destroy_state(nir_exec_state *state);

/* Run from the entry point. active_mask selects executing lanes;
 * non_helper_mask selects lanes allowed to commit side effects.
 */
nir_exec_status
nir_exec_run(nir_exec *exec,
             nir_exec_state *state,
             nir_exec_mask_t active_mask,
             nir_exec_mask_t non_helper_mask);

/* Resume after a barrier stop. State is persistent, and the cursor already
 * points past the barrier. */
nir_exec_status
nir_exec_resume(nir_exec *exec, nir_exec_state *state);

/* Storage layout is def -> channel -> lane
 *
 * 32-bit: [ lane0 ][ lane1 ][ lane2 ][ lane3 ]
 *           word0    word1    word2    word3
 * 64-bit: [   lane0   ][   lane1   ][   lane2   ][   lane3   ]
 *          word0 word1 word2 word3 word4 word5 word6 word7
 */
static inline uint32_t *
nir_exec_def_storage(nir_exec_state *state, nir_def *def, uint32_t chan)
{
   uint32_t words = (def->bit_size == 64) ? 2u : 1u;
   return &state->storage[state->exec->ssa[def->index]] + chan * NIR_EXEC_WAVESIZE * words;
}

/* Execute a scalar 32-bit atomic RMW and return the pre-update value.
 * ALU-backed atomics reuse the constant-fold evaluator.
 * xchg/cmpxchg are handled directly because they have no ALU opcode.
 */
static inline uint32_t
nir_exec_atomic_rmw(nir_atomic_op op, uint32_t *mem, uint32_t data, uint32_t cmp)
{
   uint32_t old = *mem;
   nir_op alu = nir_atomic_op_to_alu(op);
   if (alu != nir_num_opcodes) {
      nir_const_value s0 = { .u32 = old };
      nir_const_value s1 = { .u32 = data };
      nir_const_value res = { 0 };

      nir_const_value *srcp[2] = { &s0, &s1 };
      nir_eval_const_opcode(alu, &res, NULL, 1, 32, srcp, 0);

      *mem = res.u32;
   } else {
      switch (op) {
      case nir_atomic_op_xchg:
         *mem = data;
         break;
      case nir_atomic_op_cmpxchg:
         if (old == cmp)
            *mem = data;
         break;
      /* fcmpxchg compares as f32, not by raw bits. */
      case nir_atomic_op_fcmpxchg: {
         nir_const_value o = { .u32 = old };
         nir_const_value c = { .u32 = cmp };
         if (o.f32 == c.f32)
            *mem = data;
         break;
      }
      default:
         UNREACHABLE("unsupported nir_atomic_op");
      }
   }
   return old;
}

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* NIR_EXEC_H */
