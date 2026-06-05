/*
 * Copyright © 2016 Broadcom
 * Copyright © 2026 yserrr <dlwognsdc610@naver.com>
 * SPDX-License-Identifier: MIT
 */

/** @file nir_exec.c
 *
 * NIR interpreter for softpipe and reference.
 * Walks NIR control flow using a per-lane mask
 * cursor and dispatches ALU/intrinsic/tex via callbacks.
 */
#include "nir_exec.h"
#include "util/macros.h"
#include "util/bitset.h"
#include "util/u_dynarray.h"
#include "nir.h"
#include "nir_constant_expressions.h"
#include "nir_exec_alu.h"
#include "nir_intrinsics.h"
#include "nir_worklist.h"

#define EXEC_WAVE_TOP_LEFT     0
#define EXEC_WAVE_TOP_RIGHT    1
#define EXEC_WAVE_BOTTOM_LEFT  2
#define EXEC_WAVE_BOTTOM_RIGHT 3

#define EXEC_LANE_BIT(w) ((nir_exec_mask_t)(1u << (w)))

static inline bool
is_per_component(nir_alu_instr *inst)
{
   return nir_op_infos[inst->op].output_size == 0;
}

/* util functions
 * exec_mask = lanes that are simultaneously
 *   - selected by the current if/else     (cond_mask)
 *   - still iterating inner loop          (loop_mask)
 *   - not skipped by a continue           (cont_mask)
 *   - not killed by terminate/return/halt (~kill_mask)
 */
static inline void
update_exec_mask(nir_exec_cursor *c)
{
   c->exec_mask = c->cond_mask & c->loop_mask &
                  c->cont_mask & ~c->kill_mask;
}

static inline void
kill_lanes(nir_exec_cursor *c, nir_exec_mask_t lanes)
{
   c->kill_mask |= lanes;
   c->loop_mask &= ~lanes;
   c->cont_mask &= ~lanes;
   update_exec_mask(c);
}

static inline void
push_cond(nir_exec_cursor *c, nir_exec_mask_t m)
{
   c->cond_stack[c->cond_sp++] = m;
}

static inline nir_exec_mask_t
pop_cond(nir_exec_cursor *c)
{
   assert(c->cond_sp > 0);
   return c->cond_stack[--c->cond_sp];
}

static inline nir_exec_mask_t
top_cond(nir_exec_cursor *c)
{
   assert(c->cond_sp > 0);
   return c->cond_stack[c->cond_sp - 1];
}

static inline void
push_loop(nir_exec_cursor *c,
          nir_exec_mask_t lm,
          nir_exec_mask_t cm)
{
   c->loop_stack[c->loop_sp] = lm;
   c->cont_stack[c->loop_sp] = cm;
   c->loop_sp++;
}

static inline void
pop_loop(nir_exec_cursor *c,
         nir_exec_mask_t *lm,
         nir_exec_mask_t *cm)
{
   assert(c->loop_sp > 0);
   c->loop_sp--;
   *lm = c->loop_stack[c->loop_sp];
   *cm = c->cont_stack[c->loop_sp];
}

static nir_exec_mask_t
eval_cond_mask(nir_exec_state *state, nir_def *cond_def)
{
   uint32_t *cond_val = nir_exec_def_storage(state, cond_def, 0);
   nir_exec_mask_t out = 0;
   nir_exec_foreach_wave(w)
   {
      if (cond_val[w])
         out |= EXEC_LANE_BIT(w);
   }
   return out;
}

/* Fetch */
static void
exec_def_fetch(nir_exec_state *state,
               nir_const_value *val, nir_def *def,
               int chan)
{
   assert(def->bit_size == 32 || def->bit_size == 64);
   uint32_t *ssa = nir_exec_def_storage(state, def, chan);
   if (def->bit_size == 64) {
      uint64_t *s = (uint64_t *)ssa;
      nir_exec_foreach_wave(w)
         val[w]
            .u64 = s[w];
   } else {
      nir_exec_foreach_wave(w)
         val[w]
            .u32 = ssa[w];
   }
}

static void
exec_fetch_alu_src(nir_exec_state *state,
                   nir_alu_src *src,
                   nir_const_value *val, uint32_t num_components)
{
   for (int c = 0; c < num_components; c++) {
      exec_def_fetch(state, val + c * NIR_EXEC_WAVESIZE,
                     src->src.ssa, src->swizzle[c]);
   }
}

static void
exec_load_const(nir_exec_state *state, nir_instr *ins)
{
   nir_load_const_instr *instr = nir_instr_as_load_const(ins);
   assert(instr->def.bit_size == 32 || instr->def.bit_size == 64);
   nir_def *def = &instr->def;
   for (int c = 0; c < def->num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(state, def, c);
      if (def->bit_size == 64) {
         uint64_t *d = (uint64_t *)dst;
         nir_exec_foreach_wave(w)
            d[w] = instr->value[c].u64;
      } else {
         nir_exec_foreach_wave(w) * (dst + w) = instr->value[c].u32;
      }
   }
}

/* Bit size to hand nir_eval_const_opcode().  Mirrors nir_opt_constant_folding:
 * it is the destination size only when the output type is size-agnostic; for a
 * fixed-output conversion (e.g. f2f64, whose output is fixed f64 but whose
 * input is a smaller agnostic float) it must be the size of an agnostic source
 * instead, or nir_eval reads the source at the wrong width. */
static unsigned
exec_alu_bit_size(const nir_alu_instr *instr)
{
   unsigned bit_size = 0;
   if (!nir_alu_type_get_type_size(nir_op_infos[instr->op].output_type))
      bit_size = instr->def.bit_size;
   for (unsigned i = 0;
        bit_size == 0 && i < nir_op_infos[instr->op].num_inputs; i++) {
      if (!nir_alu_type_get_type_size(nir_op_infos[instr->op].input_types[i]))
         bit_size = instr->src[i].src.ssa->bit_size;
   }
   return bit_size ? bit_size : 32;
}

/* Fallback for vector (output_size != 0) ALU.  Rarely hit since the pass
 * pipeline scalarizes most things; per-component ALU is bound directly to its
 * own monomorphized self-contained evaluator (bind_alu_func). */
static void
exec_vector_alu(nir_exec_state *state, nir_instr *ins)
{
   nir_alu_instr *instr = nir_instr_as_alu(ins);
   nir_def *def = &instr->def;
   int num_inputs = nir_op_infos[instr->op].num_inputs;
   nir_const_value src[NIR_ALU_MAX_INPUTS][NIR_EXEC_WAVESIZE][NIR_MAX_VEC_COMPONENTS];

   for (int input = 0; input < num_inputs; input++) {
      uint32_t num_components = nir_ssa_alu_instr_src_components(instr, input);
      nir_const_value tmp[NIR_MAX_VEC_COMPONENTS * NIR_EXEC_WAVESIZE];
      exec_fetch_alu_src(state, &instr->src[input], tmp, num_components);

      for (int w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         for (int c = 0; c < num_components; c++) {
            src[input][w][c] = tmp[c * NIR_EXEC_WAVESIZE + w];
         }
      }
   }

   for (int w = 0; w < NIR_EXEC_WAVESIZE; w++) {

      nir_const_value *srcp[NIR_ALU_MAX_INPUTS];
      for (int input = 0; input < num_inputs; input++) {
         srcp[input] = src[input][w];
      }
      nir_const_value result[NIR_MAX_VEC_COMPONENTS];
      nir_eval_const_opcode(instr->op, result, NULL,
                            def->num_components, exec_alu_bit_size(instr), srcp, 0);

      /* Write all lanes, including inactive/helper lanes.
       * Derivatives need helper lane values; see bind_alu_func.
       */
      for (int c = 0; c < def->num_components; c++) {
         uint32_t *ssa = nir_exec_def_storage(state, def, c);
         if (def->bit_size == 64)
            ((uint64_t *)ssa)[w] = result[c].u64;
         else
            ssa[w] = result[c].u32;
      }
   }
}

/* Reg */
static void
exec_decl_reg(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   assert(instr->def.bit_size == 32 || instr->def.bit_size == 64);
   const unsigned wpc = instr->def.bit_size == 64 ? 2u : 1u;

   const unsigned ncomp = nir_intrinsic_num_components(instr);
   const unsigned nelem = MAX2(nir_intrinsic_num_array_elems(instr), 1);
   const size_t words = (size_t)ncomp * nelem * NIR_EXEC_WAVESIZE * wpc;

   uint32_t *reg = nir_exec_def_storage(state, &instr->def, 0);
   /* Storage prealloc'd by exec_create_storage, here just clear the register.*/
   memset(reg, 0, words * sizeof(uint32_t));
}

static void
exec_store_reg(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   nir_def *val = instr->src[0].ssa;
   nir_def *handle = instr->src[1].ssa;
   assert(val->bit_size == 32 || val->bit_size == 64);
   unsigned wpc = val->bit_size == 64 ? 2u : 1u;

   unsigned write_mask = nir_intrinsic_write_mask(instr);

   /* fixed array offset */
   unsigned base = nir_intrinsic_base(instr);
   unsigned ncomp = val->num_components;
   unsigned per_elem_words = ncomp * NIR_EXEC_WAVESIZE * wpc;

   uint32_t *reg = nir_exec_def_storage(state, handle, 0);
   nir_exec_mask_t mask = state->cursor.exec_mask;

   for (unsigned c = 0; c < ncomp; c++) {
      if (!(write_mask & (1u << c)))
         continue;
      uint32_t *src = nir_exec_def_storage(state, val, c);
      uint32_t *dst = reg + base * per_elem_words + c * NIR_EXEC_WAVESIZE * wpc;
      if (wpc == 2) {
         uint64_t *d = (uint64_t *)dst, *s = (uint64_t *)src;
         nir_exec_foreach_active(w, mask)
         {
            d[w] = s[w];
         }
      } else {
         nir_exec_foreach_active(w, mask)
         {
            dst[w] = src[w];
         }
      }
   }
}

static void
exec_load_reg(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   assert(instr->def.bit_size == 32 || instr->def.bit_size == 64);
   unsigned wpc = instr->def.bit_size == 64 ? 2u : 1u;

   nir_def *handle = instr->src[0].ssa;
   unsigned base = nir_intrinsic_base(instr);
   unsigned ncomp = instr->def.num_components;
   unsigned per_elem_words = ncomp * NIR_EXEC_WAVESIZE * wpc;

   uint32_t *reg = nir_exec_def_storage(state, handle, 0);
   for (unsigned c = 0; c < ncomp; c++) {
      uint32_t *src = reg + base * per_elem_words + c * NIR_EXEC_WAVESIZE * wpc;
      uint32_t *dst = nir_exec_def_storage(state, &instr->def, c);
      memcpy(dst, src, sizeof(uint32_t) * NIR_EXEC_WAVESIZE * wpc);
   }
}

/* Quad derivatives */
static void
exec_ddx_coarse(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   const nir_exec_mask_t mask = state->cursor.exec_mask;
   nir_def *src_def = instr->src[0].ssa;
   nir_def *dst_def = &instr->def;

   for (unsigned c = 0; c < dst_def->num_components; c++) {
      const float *src = (float *)nir_exec_def_storage(state, src_def, c);
      float *dst = (float *)nir_exec_def_storage(state, dst_def, c);

      const float diff = src[EXEC_WAVE_BOTTOM_RIGHT] - src[EXEC_WAVE_BOTTOM_LEFT];
      nir_exec_foreach_active(w, mask)
      {
         dst[w] = diff;
      }
   }
}

static void
exec_ddx_fine(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   const nir_exec_mask_t mask = state->cursor.exec_mask;
   nir_def *src_def = instr->src[0].ssa;
   nir_def *dst_def = &instr->def;

   for (unsigned c = 0; c < dst_def->num_components; c++) {
      const float *src = (float *)nir_exec_def_storage(state, src_def, c);
      float *dst = (float *)nir_exec_def_storage(state, dst_def, c);

      const float top = src[EXEC_WAVE_TOP_RIGHT] - src[EXEC_WAVE_TOP_LEFT];
      const float bottom = src[EXEC_WAVE_BOTTOM_RIGHT] - src[EXEC_WAVE_BOTTOM_LEFT];

      if (mask & EXEC_LANE_BIT(EXEC_WAVE_TOP_LEFT))
         dst[EXEC_WAVE_TOP_LEFT] = top;
      if (mask & EXEC_LANE_BIT(EXEC_WAVE_TOP_RIGHT))
         dst[EXEC_WAVE_TOP_RIGHT] = top;
      if (mask & EXEC_LANE_BIT(EXEC_WAVE_BOTTOM_LEFT))
         dst[EXEC_WAVE_BOTTOM_LEFT] = bottom;
      if (mask & EXEC_LANE_BIT(EXEC_WAVE_BOTTOM_RIGHT))
         dst[EXEC_WAVE_BOTTOM_RIGHT] = bottom;
   }
}

static void
exec_ddy_coarse(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   const nir_exec_mask_t mask = state->cursor.exec_mask;
   nir_def *src_def = instr->src[0].ssa;
   nir_def *dst_def = &instr->def;

   for (unsigned c = 0; c < dst_def->num_components; c++) {
      const float *src = (float *)nir_exec_def_storage(state, src_def, c);
      float *dst = (float *)nir_exec_def_storage(state, dst_def, c);

      const float diff = src[EXEC_WAVE_BOTTOM_LEFT] - src[EXEC_WAVE_TOP_LEFT];
      nir_exec_foreach_active(w, mask)
      {
         dst[w] = diff;
      }
   }
}

static void
exec_ddy_fine(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   const nir_exec_mask_t mask = state->cursor.exec_mask;
   nir_def *src_def = instr->src[0].ssa;
   nir_def *dst_def = &instr->def;

   for (unsigned c = 0; c < dst_def->num_components; c++) {
      const float *src = (float *)nir_exec_def_storage(state, src_def, c);
      float *dst = (float *)nir_exec_def_storage(state, dst_def, c);

      const float left = src[EXEC_WAVE_BOTTOM_LEFT] - src[EXEC_WAVE_TOP_LEFT];
      const float right = src[EXEC_WAVE_BOTTOM_RIGHT] - src[EXEC_WAVE_TOP_RIGHT];

      if (mask & EXEC_LANE_BIT(EXEC_WAVE_TOP_LEFT))
         dst[EXEC_WAVE_TOP_LEFT] = left;
      if (mask & EXEC_LANE_BIT(EXEC_WAVE_TOP_RIGHT))
         dst[EXEC_WAVE_TOP_RIGHT] = right;
      if (mask & EXEC_LANE_BIT(EXEC_WAVE_BOTTOM_LEFT))
         dst[EXEC_WAVE_BOTTOM_LEFT] = left;
      if (mask & EXEC_LANE_BIT(EXEC_WAVE_BOTTOM_RIGHT))
         dst[EXEC_WAVE_BOTTOM_RIGHT] = right;
   }
}

/* Terminate
 * SPV_KHR_terminate_invocation and
 * GLSL `discard` after KHR_shader_terminate_invocation):
 * permanently kill the active lanes.
 */
static inline void
exec_terminate(nir_exec_state *state, UNUSED nir_instr *ins)
{
   nir_exec_cursor *c = &state->cursor;
   kill_lanes(c, c->exec_mask);
}

static inline void
exec_terminate_if(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   nir_exec_cursor *c = &state->cursor;
   nir_exec_mask_t cond = eval_cond_mask(state, instr->src[0].ssa);
   kill_lanes(c, c->exec_mask & cond);
}

/* Demote. */
static inline void
exec_demote(nir_exec_state *state, UNUSED nir_instr *ins)
{
   nir_exec_cursor *c = &state->cursor;
   c->current_non_helper_mask &= ~c->exec_mask;
}

static inline void
exec_demote_if(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   nir_exec_cursor *c = &state->cursor;
   nir_exec_mask_t cond = eval_cond_mask(state, instr->src[0].ssa);
   c->current_non_helper_mask &= ~(c->exec_mask & cond);
}

/*Helper invocation */
static inline void
exec_load_helper_invocation(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   nir_exec_cursor *c = &state->cursor;

   uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);
   nir_exec_foreach_wave(w)
   {
      dst[w] = (c->current_non_helper_mask & EXEC_LANE_BIT(w)) ? 0 : ~0u;
   }
}

/*Barrier */
static inline void
exec_barrier(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   /* Stop only at CONTROL barriers (execution_scope != NONE) so the driver can
    * resume all threads together. A pure MEMORY barrier needs no rendezvous and
    * is already satisfied by softpipe's direct-to-memory writes, so it is a no-op. */
   if (nir_intrinsic_execution_scope(instr) != SCOPE_NONE)
      state->status = NIR_EXEC_STATUS_BARRIER;
}

/* Intrinsic fallback: bound for any intrinsic with no handler/callback. */
static void
exec_unhandled_intrinsic(UNUSED nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   mesa_loge("nir_exec: unhandled intrinsic '%s'", nir_intrinsic_infos[instr->intrinsic].name);
}

/* Texture fallback: bound for any tex op with no callback. */
static void
exec_unhandled_tex(UNUSED nir_exec_state *state, nir_instr *ins)
{
   nir_tex_instr *instr = nir_instr_as_tex(ins);
   /* nir_lower_tex / nir_lower_samplers etc. fix. */
   mesa_loge("nir_exec: unsupported tex op %d", instr->op);
}

/* Jump */
static inline void
exec_break(nir_exec_state *state)
{
   /* Lanes exit current loop scope */
   nir_exec_cursor *c = &state->cursor;
   c->loop_mask &= ~c->exec_mask;
   update_exec_mask(c);
}

static inline void
exec_continue(nir_exec_state *state)
{
   /* Active lanes skip the rest of this iteration;
    * cont_mask resets to FULL at back_edge
    * so they participate in the next iteration.
    */
   nir_exec_cursor *c = &state->cursor;
   c->cont_mask &= ~c->exec_mask;
   update_exec_mask(c);
}

static inline void
exec_exit(nir_exec_state *state)
{
   nir_exec_cursor *c = &state->cursor;
   kill_lanes(c, c->exec_mask);
}

/* Uniform-signature wrappers so jumps bind to a direct handler. */
static void
exec_jump_break_h(nir_exec_state *state, UNUSED nir_instr *ins)
{
   exec_break(state);
}

static void
exec_jump_continue_h(nir_exec_state *state, UNUSED nir_instr *ins)
{
   exec_continue(state);
}

static void
exec_jump_exit_h(nir_exec_state *state, UNUSED nir_instr *ins)
{
   exec_exit(state);
}

static nir_exec_instr_fn
resolve_jump(nir_jump_type t)
{
   switch (t) {
   case nir_jump_break:
      return exec_jump_break_h;
   case nir_jump_continue:
      return exec_jump_continue_h;
   case nir_jump_return:
   case nir_jump_halt:
      return exec_jump_exit_h;

   case nir_jump_goto:
   case nir_jump_goto_if:
      /* Only structured CF reaches the executor. */
      UNREACHABLE("structured=true asserted in pre-pass");
   }
   UNREACHABLE("structured CF only");
}

/* Cfg navigation */
static void enter_cf_node(nir_exec_state *state, nir_cf_node *cf_node);
static void exit_parent(nir_exec_state *state, nir_cf_node *cf_node);

static void
enter_block(nir_exec_state *state, nir_block *block)
{
   nir_exec_cursor *c = &state->cursor;

   c->current_cf_node = &block->cf_node;
   c->current_block = block;
   c->current_op = state->exec->block_ops[block->index];
}

static void
enter_if(nir_exec_state *state, nir_if *if_node)
{
   nir_exec_cursor *c = &state->cursor;

   push_cond(c, c->cond_mask);
   nir_exec_mask_t cond_true = eval_cond_mask(state, if_node->condition.ssa);

   c->cond_mask = c->cond_mask & cond_true;
   update_exec_mask(c);

   enter_block(state, nir_if_first_then_block(if_node));
}

static void
enter_else(nir_exec_state *state, nir_if *if_node)
{
   nir_exec_cursor *c = &state->cursor;

   nir_exec_mask_t parent = top_cond(c);
   nir_exec_mask_t then_mask = c->cond_mask;
   c->cond_mask = parent & ~then_mask;
   update_exec_mask(c);

   enter_block(state, nir_if_first_else_block(if_node));
}

static void
exit_if(nir_exec_state *state, nir_if *if_node)
{
   nir_exec_cursor *c = &state->cursor;

   /* Parent's mask. */
   c->cond_mask = pop_cond(c);
   update_exec_mask(c);

   nir_cf_node *next = nir_cf_node_next(&if_node->cf_node);
   if (next != NULL)
      enter_cf_node(state, next);
   else
      exit_parent(state, if_node->cf_node.parent);
}

static void
enter_loop(nir_exec_state *state, nir_loop *loop)
{
   nir_exec_cursor *c = &state->cursor;

   push_loop(c, c->loop_mask, c->cont_mask);

   /*loop_mask = execute mask for current live lanes
    *cont_mask = FULL for fresh the state
    */
   c->loop_mask = c->exec_mask;
   c->cont_mask = NIR_EXEC_LANE_FULL;
   update_exec_mask(c);

   enter_block(state, nir_loop_first_block(loop));
}

static void
exit_loop(nir_exec_state *state, nir_loop *loop)
{
   nir_exec_cursor *c = &state->cursor;

   nir_exec_mask_t saved_loop, saved_cont;
   pop_loop(c, &saved_loop, &saved_cont);

   c->loop_mask = saved_loop;
   c->cont_mask = saved_cont;
   update_exec_mask(c);

   nir_cf_node *next = nir_cf_node_next(&loop->cf_node);
   if (next != NULL)
      enter_cf_node(state, next);
   else
      exit_parent(state, loop->cf_node.parent);
}

static void
back_edge(nir_exec_state *state, nir_loop *loop)
{
   nir_exec_cursor *c = &state->cursor;

   c->cont_mask = NIR_EXEC_LANE_FULL;
   update_exec_mask(c);

   /* All lanes left the loop → exit. */
   if (c->loop_mask == 0) {
      exit_loop(state, loop);
      return;
   }
   enter_block(state, nir_loop_first_block(loop));
}

static void
enter_cf_node(nir_exec_state *state, nir_cf_node *node)
{
   switch (node->type) {
   case nir_cf_node_block:
      enter_block(state, nir_cf_node_as_block(node));
      break;
   case nir_cf_node_if:
      enter_if(state, nir_cf_node_as_if(node));
      break;
   case nir_cf_node_loop:
      enter_loop(state, nir_cf_node_as_loop(node));
      break;
   case nir_cf_node_function:
      UNREACHABLE("function nested in function?");
   }
}

static void
exit_if_node(nir_exec_state *state, nir_if *if_node)
{
   nir_exec_cursor *c = &state->cursor;

   if (c->current_block == nir_if_last_then_block(if_node)) {
      /* end then  */
      if (!exec_list_is_empty(&if_node->else_list))
         enter_else(state, if_node);
      else
         exit_if(state, if_node);
   } else {
      /* end else */
      assert(c->current_block == nir_if_last_else_block(if_node));
      exit_if(state, if_node);
   }
}

static void
exit_loop_node(nir_exec_state *state, nir_loop *loop)
{
   /*  nir_lower_continue_constructs has run, so no continue list. */
   assert(!nir_loop_has_continue_construct(loop));
   assert(state->cursor.current_block == nir_loop_last_block(loop));
   back_edge(state, loop);
   return;
}

static inline void
exit_function(nir_exec_state *state)
{
   /* end impl -> HALT set */
   state->status = NIR_EXEC_STATUS_HALT;
}

static void
exit_parent(nir_exec_state *state, nir_cf_node *parent)
{
   switch (parent->type) {
   case nir_cf_node_if:
      exit_if_node(state, nir_cf_node_as_if(parent));
      break;
   case nir_cf_node_loop:
      exit_loop_node(state, nir_cf_node_as_loop(parent));
      break;
   case nir_cf_node_function:
      exit_function(state);
      break;
   case nir_cf_node_block:
      UNREACHABLE("a block cannot be the parent of another CF node");
   }
}

static void
step_next_block(nir_exec_state *state)
{
   nir_exec_cursor *c = &state->cursor;
   nir_cf_node *next = nir_cf_node_next(&c->current_block->cf_node);
   if (next != NULL)
      enter_cf_node(state, next);
   else
      exit_parent(state, c->current_block->cf_node.parent);
}

/* SSA undef set zero */
static inline void
exec_undef_instr(nir_exec_state *state, nir_instr *ins)
{
   nir_undef_instr *u = nir_instr_as_undef(ins);
   for (unsigned c = 0; c < u->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(state, &u->def, c);
      nir_exec_foreach_wave(w)
         dst[w] = 0;
   }
}

/* Instr types the lowering pipeline must have removed (phi/call/deref/cmat).
 * Binding one keeps operation dispatch direct while still trapping a stray. */
static void
exec_unreachable_instr(UNUSED nir_exec_state *state, UNUSED nir_instr *ins)
{
   UNREACHABLE("unsupported instr type (should have been lowered)");
}

static void
exec_one_instr(nir_exec_state *state)
{
   nir_exec_cursor *c = &state->cursor;
   /* Advance before the call so barriers resume at the following operation and
    * storage-native ALU handlers can read their metadata from current_op[-1]. */
   const struct nir_exec_op *op = c->current_op++;

   /* Handler and instruction were predecoded into one contiguous operation, so
    * this is a single indirect call with no NIR link walk or handler lookup. */
   op->handler(state, op->instr);
}

/* The instruction loop, shared by run (fresh start) and resume (barrier).
 * Runs until status leaves CONTINUE (HALT at function end, or BARRIER).
 */
static void
nir_exec_loop(nir_exec_state *state)
{
   nir_exec_cursor *c = &state->cursor;

   state->status = NIR_EXEC_STATUS_CONTINUE;
   while (state->status == NIR_EXEC_STATUS_CONTINUE) {
      if (c->current_op->handler != NULL)
         exec_one_instr(state);
      else
         step_next_block(state);
   }
}

/* Entry */
nir_exec_status
nir_exec_run(nir_exec *exec,
             nir_exec_state *state,
             nir_exec_mask_t active_mask,
             nir_exec_mask_t non_helper_mask)
{
   nir_exec_cursor *c = &state->cursor;

   c->cond_mask = active_mask;
   c->loop_mask = NIR_EXEC_LANE_FULL;
   c->cont_mask = NIR_EXEC_LANE_FULL;
   c->kill_mask = (nir_exec_mask_t)0;

   c->current_non_helper_mask = non_helper_mask;

   c->cond_sp = 0;
   c->loop_sp = 0;

   update_exec_mask(c);

   enter_block(state, nir_start_block(exec->impl));

   nir_exec_loop(state);
   return state->status;
}

/* Resume after a barrier stop. State is persistent, and the cursor already
 * points past the barrier.
 */
nir_exec_status
nir_exec_resume(nir_exec *exec, nir_exec_state *state)
{
   assert(state->exec == exec);
   nir_exec_loop(state);
   return state->status;
}

/* Storage mapping — liveness-based linear-scan reuse of SSA slots.
 *
 * Ported from nir_to_tgsi's ntt_live_regs / ntt_allocate_regs: each SSA def
 * gets an IP-interval [start, end], computed with block livein/liveout
 * propagation so loop-carried and barrier-spanning values stay allocated for
 * their whole live range.  A linear scan over the IPs then reuses freed slots
 * via per-size free lists, shrinking the per-invocation storage buffer.
 *
 * Registers (decl_reg) are exempt: they are mutable, may be arrays, and can
 * live across loops, so they keep unique never-reused slots like before.  The
 * runtime reads every offset through exec->ssa[def->index] (and the baked
 * alu_off, derived from it after this runs), so only the offsets assigned here
 * change — the evaluators and bindings follow automatically. */

/* Liveness-analysis scratch.  All bitsets are over impl->ssa_alloc; the
 * per-block ones are flat [block * words] arrays. */
struct ssa_live {
   nir_exec *exec;
   unsigned num;      /* impl->ssa_alloc */
   unsigned words;    /* BITSET_WORDS(num) */

   nir_def **defs;    /* def by index, for slot sizing (NULL for regs) */
   uint32_t *start;   /* interval start IP (~0 == unused) */
   uint32_t *end;     /* interval end IP */
   BITSET_WORD *exempt; /* reg handles: never RA'd */

   BITSET_WORD *bdef, *buse, *blivein, *bliveout, *bdefin, *bdefout;
   uint32_t *bstart, *bend; /* per-block start/end IP */

   unsigned cur_block;
   unsigned cur_ip;
};

static inline BITSET_WORD *
live_blk(BITSET_WORD *base, struct ssa_live *L, unsigned b)
{
   return base + (size_t)b * L->words;
}

/* Words of storage one SSA def occupies: comp * lane * (64-bit ? 2 : 1). */
static uint32_t
ssa_slot_size(struct ssa_live *L, unsigned idx)
{
   nir_def *def = L->defs[idx];
   uint32_t words = def->bit_size == 64 ? 2u : 1u;
   return NIR_EXEC_WAVESIZE * def->num_components * words;
}

static bool
live_mark_use(nir_src *src, void *data)
{
   struct ssa_live *L = data;
   unsigned idx = src->ssa->index;
   if (BITSET_TEST(L->exempt, idx))
      return true;
   if (!BITSET_TEST(live_blk(L->bdef, L, L->cur_block), idx))
      BITSET_SET(live_blk(L->buse, L, L->cur_block), idx);
   L->start[idx] = MIN2(L->start[idx], L->cur_ip);
   L->end[idx] = MAX2(L->end[idx], L->cur_ip);
   return true;
}

static bool
live_mark_def(nir_def *def, void *data)
{
   struct ssa_live *L = data;
   unsigned idx = def->index;
   if (BITSET_TEST(L->exempt, idx))
      return true;
   assert(def->bit_size == 32 || def->bit_size == 64);
   L->defs[idx] = def;
   BITSET_SET(live_blk(L->bdef, L, L->cur_block), idx);
   BITSET_SET(live_blk(L->bdefout, L, L->cur_block), idx);
   L->start[idx] = MIN2(L->start[idx], L->cur_ip);
   L->end[idx] = MAX2(L->end[idx], L->cur_ip);
   return true;
}

/* Per-block def/use sets and per-def IP intervals (local extent only). */
static void
ssa_live_setup(struct ssa_live *L)
{
   unsigned ip = 0;
   nir_foreach_block(block, L->exec->impl) {
      L->cur_block = block->index;
      L->bstart[block->index] = ip;
      nir_foreach_instr(instr, block) {
         L->cur_ip = ip;
         /* decl_reg's def is the exempt reg handle; skip the whole instr. */
         if (!(instr->type == nir_instr_type_intrinsic &&
               nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_decl_reg)) {
            nir_foreach_src(instr, live_mark_use, L);
            nir_foreach_def(instr, live_mark_def, L);
         }
         ip++;
      }
      L->bend[block->index] = ip;

      /* A structured `if` reads its condition at the end of the block, but the
       * condition is not an instruction src, so nir_foreach_src misses it.
       * Mark it live here (mirrors nir_liveness's set_src_live on the
       * following_if) or its slot could be reused before eval_cond_mask. */
      nir_if *nif = nir_block_get_following_if(block);
      if (nif) {
         L->cur_ip = ip;
         live_mark_use(&nif->condition, L);
      }
   }
}

/* Dataflow propagation across the CFG (mirrors ntt_live_regs): first push
 * defin/defout forward so conditional defs don't extend a range to program
 * start, then propagate livein/liveout backward, extending each def's interval
 * end to a block's end_ip when it newly becomes liveout there (this is what
 * captures loop back-edges and barrier-spanning values). */
static void
ssa_live_propagate(struct ssa_live *L)
{
   nir_function_impl *impl = L->exec->impl;
   const unsigned nblk = impl->num_blocks;

   nir_block_worklist wl;
   nir_block_worklist_init(&wl, nblk, NULL);
   nir_foreach_block(block, impl)
      nir_block_worklist_push_tail(&wl, block);

   while (!nir_block_worklist_is_empty(&wl)) {
      nir_block *block = nir_block_worklist_pop_head(&wl);
      for (int j = 0; j < ARRAY_SIZE(block->successors); j++) {
         nir_block *succ = block->successors[j];
         if (!succ || succ->index == nblk)
            continue;
         bool changed = false;
         for (unsigned w = 0; w < L->words; w++) {
            BITSET_WORD nd = live_blk(L->bdefout, L, block->index)[w] &
                             ~live_blk(L->bdefin, L, succ->index)[w];
            if (nd) {
               live_blk(L->bdefin, L, succ->index)[w] |= nd;
               live_blk(L->bdefout, L, succ->index)[w] |= nd;
               changed = true;
            }
         }
         if (changed)
            nir_block_worklist_push_tail(&wl, succ);
      }
   }

   nir_foreach_block(block, impl)
      nir_block_worklist_push_head(&wl, block);

   while (!nir_block_worklist_is_empty(&wl)) {
      nir_block *block = nir_block_worklist_pop_head(&wl);
      const unsigned b = block->index;

      for (unsigned idx = 0; idx < L->num; idx++) {
         if (BITSET_TEST(L->exempt, idx))
            continue;

         /* liveout |= succ.livein; extend interval end on new liveout. */
         for (int j = 0; j < ARRAY_SIZE(block->successors); j++) {
            nir_block *succ = block->successors[j];
            if (!succ || succ->index == nblk)
               continue;
            bool s_in = BITSET_TEST(live_blk(L->blivein, L, succ->index), idx);
            bool b_out = BITSET_TEST(live_blk(L->bliveout, L, b), idx);
            if (s_in && !b_out) {
               if (BITSET_TEST(live_blk(L->bdefout, L, b), idx))
                  L->end[idx] = MAX2(L->end[idx], L->bend[b]);
               BITSET_SET(live_blk(L->bliveout, L, b), idx);
            }
         }

         /* livein = use | (liveout & ~def); on new livein, push preds and
          * extend interval start when the def reaches into this block. */
         bool use = BITSET_TEST(live_blk(L->buse, L, b), idx);
         bool lout = BITSET_TEST(live_blk(L->bliveout, L, b), idx);
         bool def = BITSET_TEST(live_blk(L->bdef, L, b), idx);
         bool want_in = use || (lout && !def);
         if (want_in && !BITSET_TEST(live_blk(L->blivein, L, b), idx)) {
            BITSET_SET(live_blk(L->blivein, L, b), idx);
            if (BITSET_TEST(live_blk(L->bdefin, L, b), idx))
               L->start[idx] = MIN2(L->start[idx], L->bstart[b]);
            nir_foreach_pred(pred, block)
               nir_block_worklist_push_tail(&wl, pred);
         }
      }
   }

   nir_block_worklist_fini(&wl);
}

/* Linear scan over the interval IPs assigning a storage offset to each SSA def,
 * reusing slots through per-size free lists.  Allocation for a given IP happens
 * before freeing at that IP, so a slot dying on an instruction is never reused
 * by that same instruction's dst (avoids src/dst aliasing in an evaluator). */
static uint32_t
ssa_live_allocate(struct ssa_live *L, uint32_t base, void *ctx)
{
   struct free_bucket {
      uint32_t size;
      struct util_dynarray offs; /* of uint32_t */
   };
   struct util_dynarray buckets;
   util_dynarray_init(&buckets, ctx);

   uint32_t next = base;
   uint32_t total_ip = 0;
   for (unsigned idx = 0; idx < L->num; idx++)
      if (!BITSET_TEST(L->exempt, idx) && L->start[idx] <= L->end[idx])
         total_ip = MAX2(total_ip, L->end[idx] + 1);

   for (uint32_t ip = 0; ip < total_ip; ip++) {
      /* Allocate defs starting at this IP. */
      for (unsigned idx = 0; idx < L->num; idx++) {
         if (BITSET_TEST(L->exempt, idx) || L->start[idx] != ip ||
             L->start[idx] > L->end[idx])
            continue;
         uint32_t sz = ssa_slot_size(L, idx);
         uint32_t off = ~0u;
         util_dynarray_foreach(&buckets, struct free_bucket, b) {
            if (b->size == sz && util_dynarray_num_elements(&b->offs, uint32_t)) {
               off = util_dynarray_pop(&b->offs, uint32_t);
               break;
            }
         }
         if (off == ~0u) {
            off = next;
            next += sz;
         }
         L->exec->ssa[idx] = off;
      }
      /* Free defs whose interval ends at this IP (after the allocations). */
      for (unsigned idx = 0; idx < L->num; idx++) {
         if (BITSET_TEST(L->exempt, idx) || L->end[idx] != ip ||
             L->start[idx] > L->end[idx])
            continue;
         uint32_t sz = ssa_slot_size(L, idx);
         struct free_bucket *bucket = NULL;
         util_dynarray_foreach(&buckets, struct free_bucket, b) {
            if (b->size == sz) {
               bucket = b;
               break;
            }
         }
         if (!bucket) {
            struct free_bucket nb = { .size = sz };
            util_dynarray_init(&nb.offs, ctx);
            bucket = util_dynarray_grow(&buckets, struct free_bucket, 1);
            *bucket = nb;
         }
         util_dynarray_append(&bucket->offs, L->exec->ssa[idx]);
      }
   }

   return next;
}

/* Allocate one buffer keyed by def->index, laid out as comp*lane (regs repeat
 * the layout per array element).  Registers get fixed unique slots first; SSA
 * defs are then packed by liveness so non-overlapping ranges share storage. */
static void
exec_create_storage(nir_exec *exec)
{
   nir_function_impl *impl = exec->impl;
   nir_index_ssa_defs(impl);
   nir_metadata_require(impl, nir_metadata_block_index);

   exec->ssa = ralloc_array(exec, uint32_t, impl->ssa_alloc);

   /* Registers: fixed unique slots, never reused (mutable / array / loop). */
   uint32_t next = 0;
   nir_foreach_reg_decl(decl, impl) {
      unsigned bit_size = nir_intrinsic_bit_size(decl);
      assert((bit_size == 32 || bit_size == 64) &&
             "nir_exec only supports 32/64-bit reg");
      unsigned words = bit_size == 64 ? 2u : 1u;
      unsigned ncomp = nir_intrinsic_num_components(decl);
      unsigned nelem = MAX2(nir_intrinsic_num_array_elems(decl), 1);
      exec->ssa[decl->def.index] = next;
      next += NIR_EXEC_WAVESIZE * ncomp * nelem * words;
   }
   const uint32_t reg_words = next;

   /* SSA defs: liveness-based linear-scan reuse above the register region. */
   void *ctx = ralloc_context(NULL);
   struct ssa_live L = {
      .exec = exec,
      .num = impl->ssa_alloc,
      .words = BITSET_WORDS(impl->ssa_alloc),
   };
   L.defs = rzalloc_array(ctx, nir_def *, L.num);
   L.start = ralloc_array(ctx, uint32_t, L.num);
   L.end = rzalloc_array(ctx, uint32_t, L.num);
   for (unsigned i = 0; i < L.num; i++)
      L.start[i] = ~0u;
   L.exempt = rzalloc_array(ctx, BITSET_WORD, L.words);
   nir_foreach_reg_decl(decl, impl)
      BITSET_SET(L.exempt, decl->def.index);

   const size_t blkbits = (size_t)impl->num_blocks * L.words;
   L.bdef = rzalloc_array(ctx, BITSET_WORD, blkbits);
   L.buse = rzalloc_array(ctx, BITSET_WORD, blkbits);
   L.blivein = rzalloc_array(ctx, BITSET_WORD, blkbits);
   L.bliveout = rzalloc_array(ctx, BITSET_WORD, blkbits);
   L.bdefin = rzalloc_array(ctx, BITSET_WORD, blkbits);
   L.bdefout = rzalloc_array(ctx, BITSET_WORD, blkbits);
   L.bstart = rzalloc_array(ctx, uint32_t, impl->num_blocks);
   L.bend = rzalloc_array(ctx, uint32_t, impl->num_blocks);

   ssa_live_setup(&L);
   ssa_live_propagate(&L);
   next = ssa_live_allocate(&L, reg_words, ctx);

   exec->storage_size = next;

   if (getenv("NIR_EXEC_RA_STAT")) {
      uint32_t naive = reg_words;
      for (unsigned i = 0; i < L.num; i++)
         if (!BITSET_TEST(L.exempt, i) && L.start[i] <= L.end[i])
            naive += ssa_slot_size(&L, i);
      mesa_logi("nir_exec RA: ssa_alloc=%u reg=%u naive=%u packed=%u (%.1f%% of ssa)",
                L.num, reg_words, naive, exec->storage_size,
                naive > reg_words
                   ? 100.0 * (exec->storage_size - reg_words) / (naive - reg_words)
                   : 100.0);
   }

   ralloc_free(ctx);
}

/* Resolve an intrinsic to its direct handler at bind time. A real callback maps
 * to exec->callbacks->MEMBER; an inline handler maps to itself; anything with no
 * implementation (subgroup/system-value TODO groups, cmat_load) falls to
 * exec_unhandled_intrinsic. */
static nir_exec_instr_fn
resolve_intrinsic(nir_exec *exec, nir_intrinsic_op op)
{
   switch (op) {
   case nir_intrinsic_unit_test_uniform_input:
      return exec->callbacks->unit_test_uniform_input;
   case nir_intrinsic_unit_test_assert_eq:
      return exec->callbacks->unit_test_assert_eq;
   case nir_intrinsic_unit_test_divergent_input:
      return exec->callbacks->unit_test_divergent_input;

   /* load/store */
   case nir_intrinsic_load_uniform:
      return exec->callbacks->load_uniform;
   case nir_intrinsic_load_ubo:
      return exec->callbacks->load_ubo;
   case nir_intrinsic_load_ssbo:
      return exec->callbacks->load_ssbo;
   case nir_intrinsic_load_deref:
      return exec->callbacks->load_deref;
   case nir_intrinsic_store_deref:
      return exec->callbacks->store_deref;
   case nir_intrinsic_store_ssbo:
      return exec->callbacks->store_ssbo;
   case nir_intrinsic_load_output:
      return exec->callbacks->load_output;
   case nir_intrinsic_load_constant:
      return exec->callbacks->load_constant;
   case nir_intrinsic_load_per_primitive_input:
      return exec->callbacks->load_per_primitive_input;
   case nir_intrinsic_load_per_vertex_output:
      return exec->callbacks->load_per_vertex_output;
   case nir_intrinsic_load_input_vertex:
      return exec->callbacks->load_input_vertex;
   case nir_intrinsic_load_frag_size:
      return exec->callbacks->load_frag_size;
   case nir_intrinsic_load_base_workgroup_id:
      return exec->callbacks->load_base_workgroup_id;

   /* barycentrics */
   case nir_intrinsic_load_barycentric_coord_pixel:
      return exec->callbacks->load_barycentric_coord_pixel;
   case nir_intrinsic_load_barycentric_coord_sample:
      return exec->callbacks->load_barycentric_coord_sample;
   case nir_intrinsic_load_barycentric_pixel:
      return exec->callbacks->load_barycentric_pixel;
   case nir_intrinsic_load_barycentric_centroid:
      return exec->callbacks->load_barycentric_centroid;
   case nir_intrinsic_load_barycentric_sample:
      return exec->callbacks->load_barycentric_sample;
   case nir_intrinsic_load_barycentric_at_sample:
      return exec->callbacks->load_barycentric_at_sample;
   case nir_intrinsic_load_barycentric_at_offset:
      return exec->callbacks->load_barycentric_at_offset;

   /* quad derivatives*/
   case nir_intrinsic_ddx:
   case nir_intrinsic_ddx_coarse:
      return exec_ddx_coarse;
   case nir_intrinsic_ddx_fine:
      return exec_ddx_fine;
   case nir_intrinsic_ddy:
   case nir_intrinsic_ddy_coarse:
      return exec_ddy_coarse;
   case nir_intrinsic_ddy_fine:
      return exec_ddy_fine;

   /* image */
   case nir_intrinsic_image_load:
      return exec->callbacks->image_load;
   case nir_intrinsic_image_store:
      return exec->callbacks->image_store;
   case nir_intrinsic_image_size:
      return exec->callbacks->image_size;
   case nir_intrinsic_image_samples:
      return exec->callbacks->image_samples;
   case nir_intrinsic_image_atomic:
      return exec->callbacks->image_atomic;
   case nir_intrinsic_image_atomic_swap:
      return exec->callbacks->image_atomic_swap;

   /* bindless image */
   case nir_intrinsic_bindless_image_load:
      return exec->callbacks->bindless_image_load;
   case nir_intrinsic_bindless_image_store:
      return exec->callbacks->bindless_image_store;
   case nir_intrinsic_bindless_image_size:
      return exec->callbacks->bindless_image_size;
   case nir_intrinsic_bindless_image_samples:
      return exec->callbacks->bindless_image_samples;
   case nir_intrinsic_bindless_image_atomic:
      return exec->callbacks->bindless_image_atomic;
   case nir_intrinsic_bindless_image_atomic_swap:
      return exec->callbacks->bindless_image_atomic_swap;

   /* Register intrinsics. */
   case nir_intrinsic_decl_reg:
      return exec_decl_reg;
   case nir_intrinsic_load_reg:
      return exec_load_reg;
   case nir_intrinsic_store_reg:
      return exec_store_reg;

   /* system values */
   case nir_intrinsic_load_vertex_id:
      return exec->callbacks->load_vertex_id;
   case nir_intrinsic_load_vertex_id_zero_base:
      return exec->callbacks->load_vertex_id_zero_base;
   case nir_intrinsic_load_base_vertex:
      return exec->callbacks->load_base_vertex;
   case nir_intrinsic_load_instance_id:
      return exec->callbacks->load_instance_id;
   case nir_intrinsic_load_base_instance:
      return exec->callbacks->load_base_instance;
   case nir_intrinsic_load_draw_id:
      return exec->callbacks->load_draw_id;
   case nir_intrinsic_load_front_face:
      return exec->callbacks->load_front_face;
   case nir_intrinsic_load_frag_coord:
      return exec->callbacks->load_frag_coord;
   case nir_intrinsic_load_num_workgroups:
      return exec->callbacks->load_num_workgroups;

   /* input load */
   case nir_intrinsic_load_input:
      return exec->callbacks->load_input;
   case nir_intrinsic_load_interpolated_input:
      return exec->callbacks->load_interpolated_input;
   case nir_intrinsic_load_per_vertex_input:
      return exec->callbacks->load_per_vertex_input;

   /* output store */
   case nir_intrinsic_store_output:
      return exec->callbacks->store_output;
   case nir_intrinsic_store_per_vertex_output:
      return exec->callbacks->store_per_vertex_output;

   /* geometry shader emit (counter forms produced by nir_lower_gs_intrinsics) */
   case nir_intrinsic_emit_vertex_with_counter:
      return exec->callbacks->emit_vertex_with_counter;
   case nir_intrinsic_end_primitive_with_counter:
      return exec->callbacks->end_primitive_with_counter;
   case nir_intrinsic_set_vertex_and_primitive_count:
      return exec->callbacks->set_vertex_and_primitive_count;

   /* terminate */
   case nir_intrinsic_terminate:
      return exec_terminate;
   case nir_intrinsic_terminate_if:
      return exec_terminate_if;

   /* demote. */
   case nir_intrinsic_demote:
      return exec_demote;
   case nir_intrinsic_demote_if:
      return exec_demote_if;

   case nir_intrinsic_load_helper_invocation:
      return exec_load_helper_invocation;

   /* barrier */
   case nir_intrinsic_barrier:
      return exec_barrier;

   /* ssbo */
   case nir_intrinsic_ssbo_atomic:
      return exec->callbacks->ssbo_atomic;
   case nir_intrinsic_ssbo_atomic_swap:
      return exec->callbacks->ssbo_atomic_swap;
   case nir_intrinsic_get_ssbo_size:
      return exec->callbacks->get_ssbo_size;

   /* compute system values */
   case nir_intrinsic_load_local_invocation_id:
      return exec->callbacks->load_local_invocation_id;
   case nir_intrinsic_load_local_invocation_index:
      return exec->callbacks->load_local_invocation_index;
   case nir_intrinsic_load_global_invocation_id:
      return exec->callbacks->load_global_invocation_id;
   case nir_intrinsic_load_workgroup_id:
      return exec->callbacks->load_workgroup_id;
   case nir_intrinsic_load_workgroup_size:
      return exec->callbacks->load_workgroup_size;

   /* compute shared memory */
   case nir_intrinsic_load_shared:
      return exec->callbacks->load_shared;
   case nir_intrinsic_store_shared:
      return exec->callbacks->store_shared;
   case nir_intrinsic_shared_atomic:
      return exec->callbacks->shared_atomic;
   case nir_intrinsic_shared_atomic_swap:
      return exec->callbacks->shared_atomic_swap;
   /* GS/VS system values with real callbacks */
   case nir_intrinsic_load_invocation_id:
      return exec->callbacks->load_invocation_id;
   case nir_intrinsic_load_primitive_id:
      return exec->callbacks->load_primitive_id;

   /* subgroup / shared */
   case nir_intrinsic_vote_all:
   case nir_intrinsic_vote_any:
   case nir_intrinsic_vote_ieq:
   case nir_intrinsic_ballot:
   case nir_intrinsic_read_first_invocation:
   case nir_intrinsic_read_invocation:
      /* TODO: add cb */

   /* system values callbacks */
   case nir_intrinsic_load_point_coord:
   case nir_intrinsic_load_sample_id:
   case nir_intrinsic_load_sample_pos:
   case nir_intrinsic_load_sample_mask_in:
   case nir_intrinsic_load_tess_coord:
   case nir_intrinsic_load_patch_vertices_in:
   case nir_intrinsic_load_tess_level_outer:
   case nir_intrinsic_load_tess_level_inner:
   case nir_intrinsic_load_subgroup_size:
   case nir_intrinsic_load_subgroup_invocation:
   case nir_intrinsic_load_subgroup_eq_mask:
   case nir_intrinsic_load_subgroup_ge_mask:
   case nir_intrinsic_load_subgroup_gt_mask:
   case nir_intrinsic_load_subgroup_lt_mask:
   case nir_intrinsic_load_subgroup_le_mask:
      /* TODO: add system value table cb */

   /* unsupported / future */
   case nir_intrinsic_cmat_load:
   default:
      return exec_unhandled_intrinsic;
   }
}

/* Resolve a tex op to its direct callback at bind time. */
static nir_exec_instr_fn
resolve_tex(nir_exec *exec, nir_texop op)
{
   switch (op) {
   /* Filtered sampling callback. */
   case nir_texop_tex:
      return exec->callbacks->tex;
   case nir_texop_txb:
      return exec->callbacks->txb;
   case nir_texop_txl:
      return exec->callbacks->txl;
   case nir_texop_txd:
      return exec->callbacks->txd;
   case nir_texop_tg4:
      return exec->callbacks->tg4;
   /* Unfiltered fetch.*/
   case nir_texop_txf:
      return exec->callbacks->txf;
   case nir_texop_txf_ms:
      return exec->callbacks->txf_ms;
   case nir_texop_txs:
      return exec->callbacks->txs;
   case nir_texop_query_levels:
      return exec->callbacks->query_levels;
   case nir_texop_lod:
      return exec->callbacks->lod;
   case nir_texop_texture_samples:
      return exec->callbacks->texture_samples;
   default:
      return exec_unhandled_tex;
   }
}

/* Compile each block into a contiguous operation stream.  The CFG is frozen
 * for the executor's lifetime, so instruction links and the type/op switch are
 * consumed here instead of on every execution. */
static void
exec_create_program(nir_exec *exec)
{
   nir_index_blocks(exec->impl);

   /* Count instructions directly: nir_index_instrs()'s return now includes the
    * per-block start_ip/end_ip slots (2 * num_blocks), and exec consumes none of
    * its indexing side effects, so we don't rely on it for the op-stream size. */
   unsigned num_instrs = 0;
   nir_foreach_block(block, exec->impl)
      nir_foreach_instr(instr, block)
         num_instrs++;

   /* One op per instruction plus a single zero-sentinel op per block. */
   const unsigned num_ops = num_instrs + exec->impl->num_blocks;
   exec->ops = rzalloc_array(exec, struct nir_exec_op, num_ops);
   exec->block_ops =
      ralloc_array(exec, struct nir_exec_op *, exec->impl->num_blocks);

   struct nir_exec_op *op = exec->ops;
   nir_foreach_block(block, exec->impl) {
      exec->block_ops[block->index] = op;
      nir_foreach_instr(instr, block) {
         nir_exec_instr_fn fn;
         switch (instr->type) {
         case nir_instr_type_alu: {
            nir_alu_instr *a = nir_instr_as_alu(instr);
            fn = is_per_component(a) ? bind_alu_func(a->op, exec_alu_bit_size(a))
                                     : exec_vector_alu;
            break;
         }
         case nir_instr_type_intrinsic:
            fn = resolve_intrinsic(exec, nir_instr_as_intrinsic(instr)->intrinsic);
            break;
         case nir_instr_type_tex:
            fn = resolve_tex(exec, nir_instr_as_tex(instr)->op);
            break;
         case nir_instr_type_jump:
            fn = resolve_jump(nir_instr_as_jump(instr)->type);
            break;
         case nir_instr_type_load_const:
            fn = exec_load_const;
            break;
         case nir_instr_type_undef:
            fn = exec_undef_instr;
            break;
         default:
            fn = exec_unreachable_instr;
            break;
         }
         op->handler = fn;
         op->instr = instr;
         op++;
      }
      /* Leave one zero sentinel so the hot loop detects block end without
       * touching the NIR instruction list. */
      op++;
   }
   assert(op == exec->ops + num_ops);

   /* Bake per-component ALU storage offsets so the evaluator skips the
    * per-component address math (def->index lookup + swizzle).  The word offset
    * mirrors nir_exec_def_storage exactly: exec->ssa[def->index] +
    * chan * NIR_EXEC_WAVESIZE * (64-bit ? 2 : 1). */
   unsigned total = 0;
   nir_foreach_block(block, exec->impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_alu)
            continue;
         nir_alu_instr *a = nir_instr_as_alu(instr);
         if (!is_per_component(a))
            continue;
         total += a->def.num_components * (1 + nir_op_infos[a->op].num_inputs);
      }
   }
   exec->alu_off = rzalloc_array(exec, uint32_t, total ? total : 1);
   uint32_t *off = exec->alu_off;
   nir_foreach_block(block, exec->impl) {
      struct nir_exec_op *op = exec->block_ops[block->index];
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_alu) {
            nir_alu_instr *a = nir_instr_as_alu(instr);
            if (is_per_component(a)) {
               const unsigned nc = a->def.num_components;
               const unsigned ni = nir_op_infos[a->op].num_inputs;
               op->alu_off = off;
               const unsigned dwords = a->def.bit_size == 64 ? 2u : 1u;
               for (unsigned c = 0; c < nc; c++)
                  off[c] = exec->ssa[a->def.index] + c * NIR_EXEC_WAVESIZE * dwords;
               for (unsigned j = 0; j < ni; j++) {
                  nir_def *sd = a->src[j].src.ssa;
                  const unsigned swords = sd->bit_size == 64 ? 2u : 1u;
                  for (unsigned c = 0; c < nc; c++)
                     off[nc + j * nc + c] =
                        exec->ssa[sd->index] +
                        a->src[j].swizzle[c] * NIR_EXEC_WAVESIZE * swords;
               }
               off += nc * (1 + ni);
            }
         }
         op++;
      }
   }
   assert(off == exec->alu_off + total);
}

static int
type_size(const struct glsl_type *type, bool bindless)
{
   return glsl_count_attribute_slots(type, bindless);
}

/* Return the deepest control-flow nesting in a cf list: an if counts one over
 * the deeper of its branches, a loop one over its body, blocks count nothing.
 * Recursion depth equals the nesting depth, which is tiny. */
static unsigned
cf_list_max_nesting(struct exec_list *list)
{
   unsigned max = 0;
   foreach_list_typed(nir_cf_node, node, node, list) {
      unsigned depth = 0;
      switch (node->type) {
      case nir_cf_node_if: {
         nir_if *nif = nir_cf_node_as_if(node);
         depth = 1 + MAX2(cf_list_max_nesting(&nif->then_list),
                          cf_list_max_nesting(&nif->else_list));
         break;
      }
      case nir_cf_node_loop:
         depth = 1 + cf_list_max_nesting(&nir_cf_node_as_loop(node)->body);
         break;
      case nir_cf_node_block:
         break;
      case nir_cf_node_function:
         UNREACHABLE("function nested in function?");
      }
      max = MAX2(max, depth);
   }
   return max;
}

/* Measure the cursor stack depth this shader needs, so the cond/loop/cont
 * stacks size to the real CFG instead of a fixed cap. */
static unsigned
exec_max_nesting(nir_function_impl *impl)
{
   return cf_list_max_nesting(&impl->body);
}

nir_exec *
nir_exec_create(nir_shader *s,
                nir_exec_callbacks *callbacks,
                nir_exec_option *option,
                void *private_data)
{
   NIR_PASS(_, s, nir_lower_is_helper_invocation);
   /* Structured CFG only: remove continue constructs before return lowering,
    * which only accepts loop bodies without continue constructs.
    */
   NIR_PASS(_, s, nir_lower_continue_constructs);
   /* Turn early returns into control flow. */
   NIR_PASS(_, s, nir_lower_returns);
   /* Geometry shaders: rewrite EmitVertex/EndPrimitive into the counter forms
    * (emit_vertex_with_counter / end_primitive_with_counter) plus a trailing
    * set_vertex_and_primitive_count, with incomplete-primitive trimming done in
    * NIR.  Must run before vars_to_ssa so the count variables it creates become
    * SSA.  The interpreter then only sees the counter intrinsics. */
   if (s->info.stage == MESA_SHADER_GEOMETRY)
      NIR_PASS(_, s, nir_lower_gs_intrinsics,
               nir_lower_gs_intrinsics_count_primitives |
                  nir_lower_gs_intrinsics_count_vertices_per_primitive |
                  nir_lower_gs_intrinsics_overwrite_incomplete |
                  nir_lower_gs_intrinsics_per_stream);
   /* Indirectly-indexed local arrays/vectors stay as derefs that the walker
    * can't execute; lower them to direct access before vars_to_ssa. */
   NIR_PASS(_, s, nir_lower_indirect_derefs_to_if_else_trees,
            nir_var_function_temp | nir_var_shader_temp, UINT32_MAX);
   NIR_PASS(_, s, nir_lower_vars_to_ssa);
   /* Turn system-value variable derefs (gl_FrontFacing, gl_FragCoord, ...)
    * into their load_* intrinsics that the driver callbacks handle. */
   NIR_PASS(_, s, nir_lower_system_values);
   /* Resolve sampler/texture derefs to texture_index/sampler_index (+offset),
    * which the driver tex callbacks consume. */
   NIR_PASS(_, s, nir_lower_samplers);
   /* The tex callbacks don't implement projection; lower textureProj to a
    * coordinate divide + plain texture. */
   const nir_lower_tex_options tex_options = {
      .lower_txp = ~0u,
   };
   NIR_PASS(_, s, nir_lower_tex, &tex_options);
   /* Split 64-bit shader in/out (e.g. dvec varyings) into 32-bit pairs: the
    * driver's per-float interpolation/coef storage only handles 32-bit slots,
    * while the interpreter recombines the halves (pack_64_2x32) and runs the
    * 64-bit math natively. */
   NIR_PASS(_, s, nir_lower_io, nir_var_shader_in | nir_var_shader_out,
            type_size, nir_lower_io_use_interpolated_input_intrinsics | nir_lower_io_lower_64bit_to_32);
   /* The 64-bit IO split (and other paths) emit vec2 pack_64_2x32 /
    * unpack_64_2x32, which combine *components*; the per-component ALU path maps
    * lanes onto the component axis and would mis-pair them.  Lower to the scalar
    * _split forms so the interpreter handles them per lane. */
   NIR_PASS(_, s, nir_lower_pack);
   NIR_PASS(_, s, nir_lower_alu_to_scalar, NULL, NULL);

   /* TODO: add
    *   nir_lower_tex (lower_txp, lower_rect, lower_tg4_offsets)
    *   nir_lower_returns
    *   nir_lower_idiv
    *   nir_lower_subgroups
    *   nir_lower_phis_to_scalar
    */
   /* Optimize hard: the interpreter's cost is the number of instructions it
    * executes, so every instruction removed (copy prop, CSE, algebraic, const
    * fold) and every branch flattened (peephole_select -> bcsel) or loop
    * simplified (opt_if/opt_loop) is a direct runtime win.  This mirrors the
    * nir_to_tgsi optimization loop so the nir_exec path is optimized to the same
    * level the TGSI path already gets. */
   const nir_opt_peephole_select_options peephole_select_options = {
      .limit = 8,
      .indirect_load_ok = true,
      .expensive_alu_ok = true,
   };
   bool progress;
   do {
      progress = false;
      NIR_PASS(progress, s, nir_opt_copy_prop);
      NIR_PASS(progress, s, nir_opt_remove_phis);
      NIR_PASS(progress, s, nir_opt_dce);
      NIR_PASS(progress, s, nir_opt_dead_cf);
      NIR_PASS(progress, s, nir_opt_cse);
      NIR_PASS(progress, s, nir_opt_peephole_select, &peephole_select_options);
      NIR_PASS(progress, s, nir_opt_if, nir_opt_if_optimize_phi_true_false);
      NIR_PASS(progress, s, nir_opt_algebraic);
      NIR_PASS(progress, s, nir_opt_constant_folding);
      NIR_PASS(progress, s, nir_opt_loop);
      NIR_PASS(progress, s, nir_opt_dce);
   } while (progress);

   /* Lower bools to int32 after the optimization loop: peephole_select emits
    * bcsel with a 1-bit bool condition, so bool lowering must run last to
    * convert those (and every other bool) to 32-bit consistently. */
   NIR_PASS(_, s, nir_lower_bool_to_int32);

   /* Convert out of SSA last: optimization above runs in SSA form, and the
    * walker requires phis already lowered to register copies.
    */
   NIR_PASS(_, s, nir_convert_from_ssa, /*phi_webs_only=*/true, /*consider_divergence=*/false);

   nir_exec *exec = ralloc(NULL, nir_exec);

   exec->s = s;
   exec->impl = nir_shader_get_entrypoint(s);
   exec->callbacks = callbacks;
   exec->private_data = private_data;
   exec->option = option;
   exec->max_nesting = exec_max_nesting(exec->impl);

   exec_create_storage(exec);
   exec_create_program(exec);
   return exec;
}

void
nir_exec_destroy(nir_exec *exec)
{
   ralloc_free(exec);
}

nir_exec_state *
nir_exec_create_state(nir_exec *exec)
{
   nir_exec_state *state = rzalloc(exec, nir_exec_state);
   state->exec = exec;
   state->storage = rzalloc_array(state, uint32_t, exec->storage_size);

   /* Cursor stacks sized to the shader's CFG nesting; clamp to 1 so a
    * control-flow-free shader still gets a valid (unused) allocation. */
   unsigned depth = MAX2(exec->max_nesting, 1);
   state->cursor.cond_stack = rzalloc_array(state, nir_exec_mask_t, depth);
   state->cursor.loop_stack = rzalloc_array(state, nir_exec_mask_t, depth);
   state->cursor.cont_stack = rzalloc_array(state, nir_exec_mask_t, depth);
   return state;
}

void
nir_exec_destroy_state(nir_exec_state *state)
{
   ralloc_free(state);
}
