/*
 * Copyright © 2016 Broadcom
 * Copyright © 2026 yserrr <dlwognsdc610@naver.com>
 * SPDX-License-Identifier: MIT
 */

/**
 * @file
 *
 * Small NIR interpreter for software drivers.
 *
 * Execution is 4-wide to model a fragment quad. Helper lanes may still carry
 * values needed by derivatives, while side effects are restricted by exec_mask.
 *
 * Control flow is structured. The cursor and masks are kept in nir_exec_state
 * so execution can stop at barriers and resume later.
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

/* Iterate every lane of the wave. */
#define nir_exec_foreach_wave(w) \
   for (int w = 0; w < NIR_EXEC_WAVESIZE; w++)

/* Iterate only the lanes set in `mask` (active, side-effecting lanes); others
 * are skipped.  The trailing else binds the loop body and guards a dangling
 * else in the caller. */
#define nir_exec_foreach_active(w, mask)       \
   for (int w = 0; w < NIR_EXEC_WAVESIZE; w++) \
      if (!((mask) & (1u << (w))))             \
         continue;                             \
      else

typedef struct nir_exec_state nir_exec_state;
typedef struct nir_exec nir_exec;

typedef uint8_t nir_exec_mask_t;

/* The one executor handler shape.  Every instruction — ALU, intrinsic,
 * texture, jump, ... — is bound to one of these, resolved once on the finalized
 * CFG.  It takes the per-invocation state and the instruction to run, the base
 * nir_instr, which it downcasts to its concrete derived type inside. */
typedef void (*nir_exec_instr_fn)(nir_exec_state *state, nir_instr *instr);

struct nir_exec_op {
   nir_exec_instr_fn handler;
   nir_instr *instr;
   /* Direct baked-offset pointer for storage-native per-component ALU. */
   const uint32_t *alu_off;
};

/* Driver callbacks share that signature; the two names only document intent. */
typedef nir_exec_instr_fn nir_exec_intrinsic_cb;
typedef nir_exec_instr_fn nir_exec_tex_cb;

/* Driver-provided handlers for operations that need external state, such as
 * memory, images, textures, system values, and test-only intrinsics.
 */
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

   nir_exec_intrinsic_cb load_base_vertex;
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

   /* Geometry shader emit (lowered counter forms from nir_lower_gs_intrinsics) */
   nir_exec_intrinsic_cb emit_vertex_with_counter;
   nir_exec_intrinsic_cb end_primitive_with_counter;
   nir_exec_intrinsic_cb set_vertex_and_primitive_count;
   nir_exec_intrinsic_cb load_primitive_id;
   nir_exec_intrinsic_cb load_invocation_id;

   /* SSBO atomics */
   nir_exec_intrinsic_cb ssbo_atomic;
   nir_exec_intrinsic_cb ssbo_atomic_swap;
   nir_exec_intrinsic_cb get_ssbo_size; /* Unsized array .length() */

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

/* Persistent execution position and control-flow masks.
 * exec_mask is derived from the structured-control masks and kill state:
 * exec_mask = cond_mask & loop_mask & cont_mask & ~kill_mask
 * current_non_helper_mask tracks lanes that may commit side effects.
 */
typedef struct nir_exec_cursor {
   /* Current position */
   nir_cf_node *current_cf_node;
   nir_block *current_block;
   const struct nir_exec_op *current_op;

   /* Active-lane masks */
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

typedef struct nir_exec_option {
   bool todo;
} nir_exec_option;

/* Shared executor object. Per-invocation state lives in nir_exec_state. */
typedef struct nir_exec {
   uint32_t *ssa;
   unsigned storage_size;
   /* Deepest CFG nesting; sizes the per-state cursor stacks. */
   unsigned max_nesting;
   /* Predecoded per-block operation stream.  Each operation keeps the resolved
    * handler and baked ALU metadata beside its NIR instruction, and each block
    * ends with a zero sentinel.  The hot loop walks this contiguous stream
    * instead of chasing NIR instruction links and indexing separate tables. */
   struct nir_exec_op *ops;
   struct nir_exec_op **block_ops;
   /* Baked storage word-offsets for per-component ALU, resolved on the frozen
    * CFG so the ALU evaluator skips the per-component address computation
    * (def->index lookup + swizzle).  Each operation points into this flat pool;
    * per instruction the block is laid out
    * [dst: num_components][src0: num_components]...[srcN: num_components], each
    * entry an offset (in uint32 words) into nir_exec_state::storage. */
   uint32_t *alu_off;
   nir_shader *s;
   nir_function_impl *impl;
   nir_exec_callbacks *callbacks;
   nir_exec_option *option;
   /* Driver-owned context passed to callbacks. */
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
   /* Driver-owned per-invocation data. */
   void *invocation_slot;
};

nir_exec *
nir_exec_create(nir_shader *s,
                nir_exec_callbacks *callbacks,
                nir_exec_option *option,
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
 * points past the barrier.
 */
nir_exec_status
nir_exec_resume(nir_exec *exec, nir_exec_state *state);

static inline uint32_t *
nir_exec_def_storage(nir_exec_state *state, nir_def *def, uint32_t chan)
{
   /* Storage is laid out as def -> channel -> lane.  A 64-bit value occupies
    * two 32-bit words per lane (interleaved: lane w is words [2w, 2w+1], i.e.
    * ((uint64_t *)channel_base)[w]), so the per-channel stride scales with the
    * bit size.  32-bit is the common case and its layout is unchanged. */
   uint32_t words = def->bit_size == 64 ? 2u : 1u;
   return &state->storage[state->exec->ssa[def->index]] + chan * NIR_EXEC_WAVESIZE * words;
}

/* Atomic read-modify-write on one 32-bit cell; returns the pre-op value.
 * Reducible ops go through nir_atomic_op_to_alu + the const-fold evaluator
 * (floats alias .u32/.f32); only xchg / cmpxchg have no ALU form. */
static inline uint32_t
nir_exec_atomic_rmw(nir_atomic_op op, uint32_t *mem, uint32_t data, uint32_t cmp)
{
   uint32_t old = *mem;
   nir_op alu = nir_atomic_op_to_alu(op);
   if (alu != nir_num_opcodes) {
      nir_const_value s0 = { .u32 = old }, s1 = { .u32 = data }, res;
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
      case nir_atomic_op_fcmpxchg: {
         /* float compare: NaN / -0 differ from a bit compare */
         nir_const_value o = { .u32 = old }, c = { .u32 = cmp };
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
