/*
 * Copyright © 2016 Broadcom
 * Copyright © 2026 yserrr <dlwognsdc610@naver.com>
 * SPDX-License-Identifier: MIT
 */

/** @file nir_exec.c
 *
 * NIR interpreter for software drivers. Walks NIR control flow with a
 * per-lane mask cursor and dispatches ALU/intrinsic/tex through callbacks.
 */

#include "nir_exec.h"
#include "nir_worklist.h"

#define WAVE_TOP_LEFT     0
#define WAVE_TOP_RIGHT    1
#define WAVE_BOTTOM_LEFT  2
#define WAVE_BOTTOM_RIGHT 3

#define LANE_BIT(w) ((nir_exec_mask_t)(1u << (w)))

struct free_bucket {
   uint32_t size;
   struct util_dynarray offs; /* uint32_t */
};

/* Scratch state for liveness-based SSA storage reuse.
 *
 * Intervals are tracked in linear instruction positions.  Per-block bitsets
 * are flat arrays indexed as [block * words], where each bit is a def index.
 */
struct live_ctx {
   nir_exec *exec;

   unsigned num;   /* impl->ssa_alloc; number of def-index bits */
   unsigned words; /* BITSET_WORDS(num), per-block bitset size */

   nir_def **defs;  /* SSA def by index, used for slot sizing */
   uint32_t *start; /* interval start IP */
   uint32_t *end;   /* interval end IP */

   BITSET_WORD *skip_reuse; /* defs kept in fixed slots, e.g. decl_reg handles */

   BITSET_WORD *blk_def; /* defs defined in each block */
   BITSET_WORD *blk_use; /* defs used before a local def in each block */

   BITSET_WORD *blk_defin;  /* defs that can reach each block entry */
   BITSET_WORD *blk_defout; /* defs that can reach each block exit */

   BITSET_WORD *blk_livein;  /* defs live at each block entry */
   BITSET_WORD *blk_liveout; /* defs live at each block exit */

   uint32_t *blk_start; /* first IP in each block */
   uint32_t *blk_end;   /* IP after the last instruction in each block */

   unsigned cur_block;
   unsigned cur_ip;
};

static inline bool
is_per_component(const nir_alu_instr *inst)
{
   return nir_op_infos[inst->op].output_size == 0;
}

/* Recompute exec_mask: a lane is active when simultaneously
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
      if (cond_val[w]) {
         out |= LANE_BIT(w);
      }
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
      {
         val[w].u64 = s[w];
      }
   } else {
      nir_exec_foreach_wave(w)
      {
         val[w].u32 = ssa[w];
      }
   }
}

static void
exec_fetch_alu_src(nir_exec_state *state,
                   nir_alu_src *src,
                   nir_const_value *val, uint32_t num_components)
{
   for (unsigned c = 0; c < num_components; c++) {
      exec_def_fetch(state,
                     val + c * NIR_EXEC_WAVESIZE,
                     src->src.ssa,
                     src->swizzle[c]);
   }
}

static void
exec_load_const(nir_exec_state *state, nir_instr *ins)
{
   nir_load_const_instr *instr = nir_instr_as_load_const(ins);
   assert(instr->def.bit_size == 32 || instr->def.bit_size == 64);
   nir_def *def = &instr->def;
   for (unsigned c = 0; c < def->num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(state, def, c);
      if (def->bit_size == 64) {
         uint64_t *d = (uint64_t *)dst;
         nir_exec_foreach_wave(w)
         {
            d[w] = instr->value[c].u64;
         }
      } else {
         nir_exec_foreach_wave(w)
         {
            dst[w] = instr->value[c].u32;
         }
      }
   }
}

/* Choose the bit size expected by nir_eval_const_opcode().
 *
 * Use the destination size for size-agnostic outputs; otherwise use the first
 * size-agnostic source, so fixed-output conversions read their operands at the
 * source width rather than the destination width.
 */

static unsigned
exec_alu_bit_size(const nir_alu_instr *instr)
{
   unsigned bit_size = 0;
   if (!nir_alu_type_get_type_size(nir_op_infos[instr->op].output_type))
      bit_size = instr->def.bit_size;
   for (unsigned i = 0; bit_size == 0 && i < nir_op_infos[instr->op].num_inputs; i++) {
      if (!nir_alu_type_get_type_size(nir_op_infos[instr->op].input_types[i]))
         bit_size = instr->src[i].src.ssa->bit_size;
   }
   return bit_size ? bit_size : 32;
}

/* Rarely hit: the pass pipeline scalarizes most ALU. */
static void
exec_vector_alu(nir_exec_state *state, nir_instr *ins)
{
   nir_alu_instr *instr = nir_instr_as_alu(ins);
   nir_def *def = &instr->def;
   unsigned num_inputs = nir_op_infos[instr->op].num_inputs;
   nir_const_value src[NIR_ALU_MAX_INPUTS][NIR_EXEC_WAVESIZE][NIR_MAX_VEC_COMPONENTS];

   for (unsigned input = 0; input < num_inputs; input++) {
      uint32_t num_components = nir_ssa_alu_instr_src_components(instr, input);
      nir_const_value tmp[NIR_MAX_VEC_COMPONENTS * NIR_EXEC_WAVESIZE];
      exec_fetch_alu_src(state, &instr->src[input], tmp, num_components);

      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         for (unsigned c = 0; c < num_components; c++) {
            src[input][w][c] = tmp[c * NIR_EXEC_WAVESIZE + w];
         }
      }
   }

   for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
      nir_const_value *srcp[NIR_ALU_MAX_INPUTS];
      for (unsigned input = 0; input < num_inputs; input++) {
         srcp[input] = src[input][w];
      }
      nir_const_value result[NIR_MAX_VEC_COMPONENTS];
      nir_eval_const_opcode(instr->op, result, NULL,
                            def->num_components, exec_alu_bit_size(instr), srcp, 0);

      /* Write all lanes, including inactive/helper lanes.
       * Derivatives need helper lane values; see bind_alu_func.
       */
      for (unsigned c = 0; c < def->num_components; c++) {
         uint32_t *ssa = nir_exec_def_storage(state, def, c);
         if (def->bit_size == 64) {
            ((uint64_t *)ssa)[w] = result[c].u64;
         } else {
            ssa[w] = result[c].u32;
         }
      }
   }
}

/* Reg */
static void
exec_decl_reg(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   assert(instr->def.bit_size == 32 || instr->def.bit_size == 64);

   const unsigned word_per_comp = (instr->def.bit_size == 64) ? 2u : 1u;
   const unsigned ncomp = nir_intrinsic_num_components(instr);
   const unsigned nelem = MAX2(nir_intrinsic_num_array_elems(instr), 1);
   const size_t words = (size_t)ncomp * nelem * NIR_EXEC_WAVESIZE * word_per_comp;

   uint32_t *reg = nir_exec_def_storage(state, &instr->def, 0);
   /* Storage is preallocated by create_storage; this only clears the register. */
   memset(reg, 0, words * sizeof(uint32_t));
}

static void
exec_store_reg(nir_exec_state *state, nir_instr *ins)
{
   const nir_exec_mask_t mask = state->cursor.exec_mask;
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);

   nir_def *val = instr->src[0].ssa;
   nir_def *handle = instr->src[1].ssa;
   assert(val->bit_size == 32 || val->bit_size == 64);

   const unsigned word_per_comp = val->bit_size == 64 ? 2u : 1u;
   const unsigned write_mask = nir_intrinsic_write_mask(instr);
   const unsigned base = nir_intrinsic_base(instr);
   const unsigned ncomp = val->num_components;
   const unsigned per_elem_words = ncomp * NIR_EXEC_WAVESIZE * word_per_comp;

   uint32_t *reg = nir_exec_def_storage(state, handle, 0);

   for (unsigned c = 0; c < ncomp; c++) {
      if (!(write_mask & (1u << c))) {
         continue;
      }

      uint32_t *src = nir_exec_def_storage(state, val, c);
      uint32_t *dst = reg + base * per_elem_words + c * NIR_EXEC_WAVESIZE * word_per_comp;
      if (word_per_comp == 2) {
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

   nir_def *handle = instr->src[0].ssa;

   const unsigned wpc = (instr->def.bit_size == 64) ? 2u : 1u;
   const unsigned base = nir_intrinsic_base(instr);
   const unsigned ncomp = instr->def.num_components;
   const unsigned per_elem_words = ncomp * NIR_EXEC_WAVESIZE * wpc;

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
   const nir_exec_mask_t mask = state->cursor.exec_mask;
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);

   nir_def *src_def = instr->src[0].ssa;
   nir_def *dst_def = &instr->def;

   for (unsigned c = 0; c < dst_def->num_components; c++) {
      float *src = (float *)nir_exec_def_storage(state, src_def, c);
      float *dst = (float *)nir_exec_def_storage(state, dst_def, c);

      const float diff = src[WAVE_BOTTOM_RIGHT] - src[WAVE_BOTTOM_LEFT];
      nir_exec_foreach_active(w, mask)
      {
         dst[w] = diff;
      }
   }
}

static void
exec_ddx_fine(nir_exec_state *state, nir_instr *ins)
{
   const nir_exec_mask_t mask = state->cursor.exec_mask;
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);

   nir_def *src_def = instr->src[0].ssa;
   nir_def *dst_def = &instr->def;

   for (unsigned c = 0; c < dst_def->num_components; c++) {
      float *src = (float *)nir_exec_def_storage(state, src_def, c);
      float *dst = (float *)nir_exec_def_storage(state, dst_def, c);

      const float top = src[WAVE_TOP_RIGHT] - src[WAVE_TOP_LEFT];
      const float bottom = src[WAVE_BOTTOM_RIGHT] - src[WAVE_BOTTOM_LEFT];

      if (mask & LANE_BIT(WAVE_TOP_LEFT))
         dst[WAVE_TOP_LEFT] = top;
      if (mask & LANE_BIT(WAVE_TOP_RIGHT))
         dst[WAVE_TOP_RIGHT] = top;
      if (mask & LANE_BIT(WAVE_BOTTOM_LEFT))
         dst[WAVE_BOTTOM_LEFT] = bottom;
      if (mask & LANE_BIT(WAVE_BOTTOM_RIGHT))
         dst[WAVE_BOTTOM_RIGHT] = bottom;
   }
}

static void
exec_ddy_coarse(nir_exec_state *state, nir_instr *ins)
{
   const nir_exec_mask_t mask = state->cursor.exec_mask;
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);

   nir_def *src_def = instr->src[0].ssa;
   nir_def *dst_def = &instr->def;

   for (unsigned c = 0; c < dst_def->num_components; c++) {
      float *src = (float *)nir_exec_def_storage(state, src_def, c);
      float *dst = (float *)nir_exec_def_storage(state, dst_def, c);

      const float diff = src[WAVE_BOTTOM_LEFT] - src[WAVE_TOP_LEFT];
      nir_exec_foreach_active(w, mask)
      {
         dst[w] = diff;
      }
   }
}

static void
exec_ddy_fine(nir_exec_state *state, nir_instr *ins)
{
   const nir_exec_mask_t mask = state->cursor.exec_mask;
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);

   nir_def *src_def = instr->src[0].ssa;
   nir_def *dst_def = &instr->def;

   for (unsigned c = 0; c < dst_def->num_components; c++) {
      float *src = (float *)nir_exec_def_storage(state, src_def, c);
      float *dst = (float *)nir_exec_def_storage(state, dst_def, c);

      const float left = src[WAVE_BOTTOM_LEFT] - src[WAVE_TOP_LEFT];
      const float right = src[WAVE_BOTTOM_RIGHT] - src[WAVE_TOP_RIGHT];

      if (mask & LANE_BIT(WAVE_TOP_LEFT))
         dst[WAVE_TOP_LEFT] = left;
      if (mask & LANE_BIT(WAVE_TOP_RIGHT))
         dst[WAVE_TOP_RIGHT] = right;
      if (mask & LANE_BIT(WAVE_BOTTOM_LEFT))
         dst[WAVE_BOTTOM_LEFT] = left;
      if (mask & LANE_BIT(WAVE_BOTTOM_RIGHT))
         dst[WAVE_BOTTOM_RIGHT] = right;
   }
}

/* Terminate/discard permanently kills the active lanes. */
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
   const nir_exec_mask_t cond = eval_cond_mask(state, instr->src[0].ssa);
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

/* Helper invocation */
static inline void
exec_load_helper_invocation(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);
   nir_exec_cursor *c = &state->cursor;

   uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);
   nir_exec_foreach_wave(w)
   {
      dst[w] = (c->current_non_helper_mask & LANE_BIT(w)) ? 0 : ~0u;
   }
}

/* Barrier */
static inline void
exec_barrier(nir_exec_state *state, nir_instr *ins)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(ins);

   /* Only barriers with an execution scope suspend execution.  Barriers with
    * execution_scope == NONE are memory-only and do not require an executor-level
    * rendezvous.
    */
   if (nir_intrinsic_execution_scope(instr) != SCOPE_NONE) {
      state->status = NIR_EXEC_STATUS_BARRIER;
   }
}

/* Fallback for any op with no bound handler/callback: log and do nothing, so an
 * unbound intrinsic or tex op degrades gracefully instead of dereferencing a
 * NULL handler. */
static void
exec_unhandled(UNUSED nir_exec_state *state, nir_instr *instr)
{
   mesa_loge("nir_exec: unhandled op (instr type %d)", instr->type);
}

/* Jump handlers, bound directly into the op stream. */
static void
exec_break(nir_exec_state *state, UNUSED nir_instr *ins)
{
   /* Active lanes leave the current loop scope. */
   nir_exec_cursor *c = &state->cursor;
   c->loop_mask &= ~c->exec_mask;
   update_exec_mask(c);
}

static void
exec_continue(nir_exec_state *state, UNUSED nir_instr *ins)
{
   /* Active lanes skip the rest of this iteration;
    * cont_mask resets to FULL at back_edge
    * so they participate in the next iteration.
    */
   nir_exec_cursor *c = &state->cursor;
   c->cont_mask &= ~c->exec_mask;
   update_exec_mask(c);
}

static void
exec_exit(nir_exec_state *state, UNUSED nir_instr *ins)
{
   nir_exec_cursor *c = &state->cursor;
   kill_lanes(c, c->exec_mask);
}

static nir_exec_instr_fn
bind_jump(nir_jump_type t)
{
   switch (t) {
   case nir_jump_break:
      return exec_break;
   case nir_jump_continue:
      return exec_continue;
   case nir_jump_return:
   case nir_jump_halt:
      return exec_exit;

   case nir_jump_goto:
   case nir_jump_goto_if:
      /* Only structured CF reaches the executor. */
      UNREACHABLE("structured=true asserted in pre-pass");
   }
   UNREACHABLE("structured CF only");
}

/* CFG navigation */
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
enter_if(nir_exec_state *state, nir_if *nif)
{
   nir_exec_cursor *c = &state->cursor;

   push_cond(c, c->cond_mask);
   nir_exec_mask_t cond_true = eval_cond_mask(state, nif->condition.ssa);

   c->cond_mask = c->cond_mask & cond_true;
   update_exec_mask(c);

   enter_block(state, nir_if_first_then_block(nif));
}

static void
enter_else(nir_exec_state *state, nir_if *nif)
{
   nir_exec_cursor *c = &state->cursor;

   nir_exec_mask_t parent = top_cond(c);
   nir_exec_mask_t then_mask = c->cond_mask;
   c->cond_mask = parent & ~then_mask;
   update_exec_mask(c);

   enter_block(state, nir_if_first_else_block(nif));
}

static void
exit_if(nir_exec_state *state, nir_if *if_node)
{
   nir_exec_cursor *c = &state->cursor;

   /* Restore the parent's mask. */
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

   /* loop_mask = lanes live entering the loop; cont_mask = FULL (fresh). */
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
      return;
   case nir_cf_node_if:
      enter_if(state, nir_cf_node_as_if(node));
      return;
   case nir_cf_node_loop:
      enter_loop(state, nir_cf_node_as_loop(node));
      return;
   case nir_cf_node_function:
      UNREACHABLE("function nested in function?");
   }
}

static void
exit_if_node(nir_exec_state *state, nir_if *nif)
{
   nir_exec_cursor *c = &state->cursor;

   if (c->current_block == nir_if_last_then_block(nif)) {
      /* end then */
      if (!exec_list_is_empty(&nif->else_list))
         enter_else(state, nif);
      else
         exit_if(state, nif);
   } else {
      /* end else */
      assert(c->current_block == nir_if_last_else_block(nif));
      exit_if(state, nif);
   }
}

static void
exit_loop_node(nir_exec_state *state, nir_loop *loop)
{
   /* nir_lower_continue_constructs has run, so no continue list. */
   assert(!nir_loop_has_continue_construct(loop));
   assert(state->cursor.current_block == nir_loop_last_block(loop));
   back_edge(state, loop);
}

static inline void
exit_function(nir_exec_state *state)
{
   /* Reached the end of the function impl; signal HALT. */
   state->status = NIR_EXEC_STATUS_HALT;
}

static void
exit_parent(nir_exec_state *state, nir_cf_node *parent)
{
   switch (parent->type) {
   case nir_cf_node_if:
      exit_if_node(state, nir_cf_node_as_if(parent));
      return;
   case nir_cf_node_loop:
      exit_loop_node(state, nir_cf_node_as_loop(parent));
      return;
   case nir_cf_node_function:
      exit_function(state);
      return;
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

/* Undefined SSA values evaluate to zero. */
static inline void
exec_undef_instr(nir_exec_state *state, nir_instr *ins)
{
   nir_undef_instr *u = nir_instr_as_undef(ins);
   for (unsigned c = 0; c < u->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(state, &u->def, c);
      nir_exec_foreach_wave(w)
      {
         dst[w] = 0;
      }
   }
}

/* Instr types the lowering pipeline must have removed (phi/call/deref/cmat).
 * Binding one keeps exec_one_instr branchless while still trapping a stray. */
static void
exec_unreachable_instr(UNUSED nir_exec_state *state, UNUSED nir_instr *ins)
{
   UNREACHABLE("unsupported instr type (should have been lowered)");
}

static void
exec_one_instr(nir_exec_state *state)
{
   nir_exec_cursor *c = &state->cursor;

   const nir_exec_op *op = c->current_op++;

   op->handler(state, op->instr);
}

/* The instruction loop, shared by run (fresh start) and resume (barrier). */
static void
nir_exec_loop(nir_exec *exec, nir_exec_state *state)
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

   nir_exec_loop(exec, state);
   return state->status;
}

/* Resume after a barrier stop. State is persistent, and the cursor already
 * points past the barrier.
 */
nir_exec_status
nir_exec_resume(nir_exec *exec, nir_exec_state *state)
{
   nir_exec_loop(exec, state);
   return state->status;
}

/* Resolve a driver callback (intrinsic or tex), falling back to the no-op
 * handler when the driver leaves it unset. */
static nir_exec_instr_fn
bind_cb(nir_exec_instr_fn cb)
{
   return cb ? cb : exec_unhandled;
}

/* Bind an intrinsic to its handler. */
static nir_exec_instr_fn
bind_intrinsic(nir_exec *exec, nir_intrinsic_op op)
{
   switch (op) {
   /* Register intrinsics. */
   case nir_intrinsic_decl_reg:
      return exec_decl_reg;
   case nir_intrinsic_load_reg:
      return exec_load_reg;
   case nir_intrinsic_store_reg:
      return exec_store_reg;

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

   case nir_intrinsic_unit_test_uniform_input:
      return bind_cb(exec->callbacks->unit_test_uniform_input);
   case nir_intrinsic_unit_test_assert_eq:
      return bind_cb(exec->callbacks->unit_test_assert_eq);
   case nir_intrinsic_unit_test_divergent_input:
      return bind_cb(exec->callbacks->unit_test_divergent_input);

   /* load/store */
   case nir_intrinsic_load_uniform:
      return bind_cb(exec->callbacks->load_uniform);
   case nir_intrinsic_load_ubo:
      return bind_cb(exec->callbacks->load_ubo);
   case nir_intrinsic_load_ssbo:
      return bind_cb(exec->callbacks->load_ssbo);
   case nir_intrinsic_load_deref:
      return bind_cb(exec->callbacks->load_deref);
   case nir_intrinsic_store_deref:
      return bind_cb(exec->callbacks->store_deref);
   case nir_intrinsic_store_ssbo:
      return bind_cb(exec->callbacks->store_ssbo);
   case nir_intrinsic_load_output:
      return bind_cb(exec->callbacks->load_output);
   case nir_intrinsic_load_constant:
      return bind_cb(exec->callbacks->load_constant);
   case nir_intrinsic_load_per_primitive_input:
      return bind_cb(exec->callbacks->load_per_primitive_input);
   case nir_intrinsic_load_per_vertex_output:
      return bind_cb(exec->callbacks->load_per_vertex_output);
   case nir_intrinsic_load_input_vertex:
      return bind_cb(exec->callbacks->load_input_vertex);
   case nir_intrinsic_load_frag_size:
      return bind_cb(exec->callbacks->load_frag_size);
   case nir_intrinsic_load_base_workgroup_id:
      return bind_cb(exec->callbacks->load_base_workgroup_id);

   /* barycentrics */
   case nir_intrinsic_load_barycentric_coord_pixel:
      return bind_cb(exec->callbacks->load_barycentric_coord_pixel);
   case nir_intrinsic_load_barycentric_coord_sample:
      return bind_cb(exec->callbacks->load_barycentric_coord_sample);
   case nir_intrinsic_load_barycentric_pixel:
      return bind_cb(exec->callbacks->load_barycentric_pixel);
   case nir_intrinsic_load_barycentric_centroid:
      return bind_cb(exec->callbacks->load_barycentric_centroid);
   case nir_intrinsic_load_barycentric_sample:
      return bind_cb(exec->callbacks->load_barycentric_sample);
   case nir_intrinsic_load_barycentric_at_sample:
      return bind_cb(exec->callbacks->load_barycentric_at_sample);
   case nir_intrinsic_load_barycentric_at_offset:
      return bind_cb(exec->callbacks->load_barycentric_at_offset);

   /* image */
   case nir_intrinsic_image_load:
      return bind_cb(exec->callbacks->image_load);
   case nir_intrinsic_image_store:
      return bind_cb(exec->callbacks->image_store);
   case nir_intrinsic_image_size:
      return bind_cb(exec->callbacks->image_size);
   case nir_intrinsic_image_samples:
      return bind_cb(exec->callbacks->image_samples);
   case nir_intrinsic_image_atomic:
      return bind_cb(exec->callbacks->image_atomic);
   case nir_intrinsic_image_atomic_swap:
      return bind_cb(exec->callbacks->image_atomic_swap);

   /* bindless image */
   case nir_intrinsic_bindless_image_load:
      return bind_cb(exec->callbacks->bindless_image_load);
   case nir_intrinsic_bindless_image_store:
      return bind_cb(exec->callbacks->bindless_image_store);
   case nir_intrinsic_bindless_image_size:
      return bind_cb(exec->callbacks->bindless_image_size);
   case nir_intrinsic_bindless_image_samples:
      return bind_cb(exec->callbacks->bindless_image_samples);
   case nir_intrinsic_bindless_image_atomic:
      return bind_cb(exec->callbacks->bindless_image_atomic);
   case nir_intrinsic_bindless_image_atomic_swap:
      return bind_cb(exec->callbacks->bindless_image_atomic_swap);

   /* system values */
   case nir_intrinsic_load_vertex_id:
      return bind_cb(exec->callbacks->load_vertex_id);
   case nir_intrinsic_load_vertex_id_zero_base:
      return bind_cb(exec->callbacks->load_vertex_id_zero_base);
   case nir_intrinsic_load_base_vertex:
      return bind_cb(exec->callbacks->load_base_vertex);
   case nir_intrinsic_load_instance_id:
      return bind_cb(exec->callbacks->load_instance_id);
   case nir_intrinsic_load_base_instance:
      return bind_cb(exec->callbacks->load_base_instance);
   case nir_intrinsic_load_draw_id:
      return bind_cb(exec->callbacks->load_draw_id);
   case nir_intrinsic_load_front_face:
      return bind_cb(exec->callbacks->load_front_face);
   case nir_intrinsic_load_frag_coord:
      return bind_cb(exec->callbacks->load_frag_coord);
   case nir_intrinsic_load_num_workgroups:
      return bind_cb(exec->callbacks->load_num_workgroups);

   /* input load */
   case nir_intrinsic_load_input:
      return bind_cb(exec->callbacks->load_input);
   case nir_intrinsic_load_interpolated_input:
      return bind_cb(exec->callbacks->load_interpolated_input);
   case nir_intrinsic_load_per_vertex_input:
      return bind_cb(exec->callbacks->load_per_vertex_input);

   /* output store */
   case nir_intrinsic_store_output:
      return bind_cb(exec->callbacks->store_output);
   case nir_intrinsic_store_per_vertex_output:
      return bind_cb(exec->callbacks->store_per_vertex_output);

   /* geometry shader emit (counter forms produced by nir_lower_gs_intrinsics) */
   case nir_intrinsic_emit_vertex_with_counter:
      return bind_cb(exec->callbacks->emit_vertex_with_counter);
   case nir_intrinsic_end_primitive_with_counter:
      return bind_cb(exec->callbacks->end_primitive_with_counter);
   case nir_intrinsic_set_vertex_and_primitive_count:
      return bind_cb(exec->callbacks->set_vertex_and_primitive_count);

   /* ssbo */
   case nir_intrinsic_ssbo_atomic:
      return bind_cb(exec->callbacks->ssbo_atomic);
   case nir_intrinsic_ssbo_atomic_swap:
      return bind_cb(exec->callbacks->ssbo_atomic_swap);
   case nir_intrinsic_get_ssbo_size:
      return bind_cb(exec->callbacks->get_ssbo_size);

   /* compute system values */
   case nir_intrinsic_load_local_invocation_id:
      return bind_cb(exec->callbacks->load_local_invocation_id);
   case nir_intrinsic_load_local_invocation_index:
      return bind_cb(exec->callbacks->load_local_invocation_index);
   case nir_intrinsic_load_global_invocation_id:
      return bind_cb(exec->callbacks->load_global_invocation_id);
   case nir_intrinsic_load_workgroup_id:
      return bind_cb(exec->callbacks->load_workgroup_id);
   case nir_intrinsic_load_workgroup_size:
      return bind_cb(exec->callbacks->load_workgroup_size);

   /* compute shared memory */
   case nir_intrinsic_load_shared:
      return bind_cb(exec->callbacks->load_shared);
   case nir_intrinsic_store_shared:
      return bind_cb(exec->callbacks->store_shared);
   case nir_intrinsic_shared_atomic:
      return bind_cb(exec->callbacks->shared_atomic);
   case nir_intrinsic_shared_atomic_swap:
      return bind_cb(exec->callbacks->shared_atomic_swap);

   /* GS/VS system values */
   case nir_intrinsic_load_invocation_id:
      return bind_cb(exec->callbacks->load_invocation_id);
   case nir_intrinsic_load_primitive_id:
      return bind_cb(exec->callbacks->load_primitive_id);

   /* FS system values */
   case nir_intrinsic_load_point_coord:
      return bind_cb(exec->callbacks->load_point_coord);
   case nir_intrinsic_load_sample_id:
      return bind_cb(exec->callbacks->load_sample_id);
   case nir_intrinsic_load_sample_pos:
      return bind_cb(exec->callbacks->load_sample_pos);
   case nir_intrinsic_load_sample_mask_in:
      return bind_cb(exec->callbacks->load_sample_mask_in);

   default:
      return exec_unhandled;
   }
}

/* Bind a tex op to its driver callback (NULL-safe via bind_cb). */
static nir_exec_instr_fn
bind_tex(nir_exec *exec, nir_texop op)
{
   switch (op) {
   /* Filtered sampling callback. */
   case nir_texop_tex:
      return bind_cb(exec->callbacks->tex);
   case nir_texop_txb:
      return bind_cb(exec->callbacks->txb);
   case nir_texop_txl:
      return bind_cb(exec->callbacks->txl);
   case nir_texop_txd:
      return bind_cb(exec->callbacks->txd);
   case nir_texop_tg4:
      return bind_cb(exec->callbacks->tg4);
   /* Unfiltered fetch. */
   case nir_texop_txf:
      return bind_cb(exec->callbacks->txf);
   case nir_texop_txf_ms:
      return bind_cb(exec->callbacks->txf_ms);
   case nir_texop_txs:
      return bind_cb(exec->callbacks->txs);
   case nir_texop_query_levels:
      return bind_cb(exec->callbacks->query_levels);
   case nir_texop_lod:
      return bind_cb(exec->callbacks->lod);
   case nir_texop_texture_samples:
      return bind_cb(exec->callbacks->texture_samples);
   default:
      return exec_unhandled;
   }
}

/* Predecode each block into a contiguous operation stream. */
static void
bind_function(nir_exec *exec)
{
   nir_index_blocks(exec->impl);

   unsigned num_instrs = 0;
   nir_foreach_block(block, exec->impl) {
      nir_foreach_instr(instr, block) {
         num_instrs++;
      }
   }

   /* One op per instruction + single NULL per block. */
   const unsigned num_ops = num_instrs + exec->impl->num_blocks;
   exec->ops = rzalloc_array(exec, struct nir_exec_op, num_ops);
   exec->block_ops = ralloc_array(exec, struct nir_exec_op *, exec->impl->num_blocks);

   nir_exec_op *op = exec->ops;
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
            fn = bind_intrinsic(exec, nir_instr_as_intrinsic(instr)->intrinsic);
            break;
         case nir_instr_type_tex:
            fn = bind_tex(exec, nir_instr_as_tex(instr)->op);
            break;
         case nir_instr_type_jump:
            fn = bind_jump(nir_instr_as_jump(instr)->type);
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

      /* Leave one NULL handler to mark the end of the block. */
      op++;
   }
   assert(op == exec->ops + num_ops);

   /* Bake per-component ALU storage offsets. */
   unsigned total = 0;
   nir_foreach_block(block, exec->impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_alu) {
            continue;
         }
         nir_alu_instr *a = nir_instr_as_alu(instr);
         if (!is_per_component(a)) {
            continue;
         }
         total += a->def.num_components * (1 + nir_op_infos[a->op].num_inputs);
      }
   }

   exec->alu_offset = rzalloc_array(exec, uint32_t, total ? total : 1);
   uint32_t *off = exec->alu_offset;
   nir_foreach_block(block, exec->impl) {
      struct nir_exec_op *op = exec->block_ops[block->index];
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_alu) {
            nir_alu_instr *instr_alu = nir_instr_as_alu(instr);

            if (is_per_component(instr_alu)) {
               const unsigned nc = instr_alu->def.num_components;
               const unsigned ni = nir_op_infos[instr_alu->op].num_inputs;
               const unsigned dwords = instr_alu->def.bit_size == 64 ? 2u : 1u;

               op->alu_off = off;

               for (unsigned c = 0; c < nc; c++) {
                  off[c] = exec->ssa[instr_alu->def.index] + c * NIR_EXEC_WAVESIZE * dwords;
               }

               for (unsigned j = 0; j < ni; j++) {
                  nir_def *sd = instr_alu->src[j].src.ssa;
                  const unsigned swords = sd->bit_size == 64 ? 2u : 1u;
                  for (unsigned c = 0; c < nc; c++) {
                     off[nc + j * nc + c] = exec->ssa[sd->index] +
                                            instr_alu->src[j].swizzle[c] * NIR_EXEC_WAVESIZE * swords;
                  }
               }
               off += nc * (1 + ni);
            }
         }
         op++;
      }
   }
   assert(off == exec->alu_offset + total);
}

static int
type_size(const struct glsl_type *type, bool bindless)
{
   return glsl_count_attribute_slots(type, bindless);
}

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

/* Return the maximum if/loop nesting depth in a cf list. */
static unsigned
find_cf_list_max_nesting(nir_function_impl *impl)
{
   return cf_list_max_nesting(&impl->body);
}

static void
optimize_nir(nir_shader *s)
{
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
}

/* Normalize NIR to the executor's input form:
 * remove structured-only constructs and indirect temp derefs,
 * then eliminate SSA phis for the CFG walker.
 */
static void
lower_nir(nir_shader *s)
{
   NIR_PASS(_, s, nir_lower_is_helper_invocation);
   /* Remove continue constructs before return lowering, which rejects them. */
   NIR_PASS(_, s, nir_lower_continue_constructs);
   NIR_PASS(_, s, nir_lower_returns);

   /* Lower GS emit/end to counter intrinsics and vertex/primitive counts
    * before vars_to_ssa, so the generated count variables become SSA. */
   if (s->info.stage == MESA_SHADER_GEOMETRY) {
      NIR_PASS(_, s, nir_lower_gs_intrinsics,
               nir_lower_gs_intrinsics_count_primitives |
                  nir_lower_gs_intrinsics_count_vertices_per_primitive |
                  nir_lower_gs_intrinsics_overwrite_incomplete |
                  nir_lower_gs_intrinsics_per_stream);
   }

   NIR_PASS(_, s, nir_lower_indirect_derefs_to_if_else_trees, nir_var_function_temp | nir_var_shader_temp, UINT32_MAX);
   NIR_PASS(_, s, nir_lower_vars_to_ssa);
   NIR_PASS(_, s, nir_lower_system_values);

   /* Lower sampler/texture derefs to texture_index/sampler_index and offset. */
   NIR_PASS(_, s, nir_lower_samplers);

   /* Lower texture projection; tex callbacks expect already-divided coordinates. */
   const nir_lower_tex_options tex_options = {
      .lower_txp = ~0u,
   };

   NIR_PASS(_, s, nir_lower_tex, &tex_options);
   NIR_PASS(_, s, nir_lower_io,
            nir_var_shader_in | nir_var_shader_out,
            type_size,
            nir_lower_io_use_interpolated_input_intrinsics | nir_lower_io_lower_64bit_to_32);

   NIR_PASS(_, s, nir_lower_pack);
   NIR_PASS(_, s, nir_lower_alu_to_scalar, NULL, NULL);

   optimize_nir(s);

   /* Lower 1-bit bools left by the optimization loop. */
   NIR_PASS(_, s, nir_lower_bool_to_int32);
   NIR_PASS(_, s, nir_convert_from_ssa, /*phi_webs_only=*/true, /*consider_divergence=*/false);
}

/* Assign storage offsets for SSA defs with liveness-based slot reuse.
 *
 * SSA defs get conservative instruction intervals, extended across CFG edges
 * with block livein/liveout propagation. Non-overlapping intervals reuse
 * same-sized slots from free lists.
 *
 * decl_reg registers keep fixed, never-reused slots because they are mutable
 * and may be arrays.  Runtime accesses go through exec->ssa[], so only the
 * assigned offsets change.
 */
static inline BITSET_WORD *
live_blk(BITSET_WORD *base, struct live_ctx *live, unsigned b)
{
   /* Per-block bitsets are flat [block * words] arrays. */
   return base + (size_t)b * live->words;
}

static uint32_t
ssa_slot_size(struct live_ctx *live, unsigned idx)
{
   nir_def *def = live->defs[idx];
   uint32_t words = def->bit_size == 64 ? 2u : 1u;
   return NIR_EXEC_WAVESIZE * def->num_components * words;
}

static bool
live_mark_use(nir_src *src, void *data)
{
   struct live_ctx *live = data;
   unsigned idx = src->ssa->index;

   if (BITSET_TEST(live->skip_reuse, idx))
      return true;

   if (!BITSET_TEST(live_blk(live->blk_def, live, live->cur_block), idx))
      BITSET_SET(live_blk(live->blk_use, live, live->cur_block), idx);

   live->start[idx] = MIN2(live->start[idx], live->cur_ip);
   live->end[idx] = MAX2(live->end[idx], live->cur_ip);
   return true;
}

static bool
live_mark_def(nir_def *def, void *data)
{
   struct live_ctx *live = data;
   unsigned idx = def->index;

   if (BITSET_TEST(live->skip_reuse, idx))
      return true;

   live->defs[idx] = def;

   BITSET_SET(live_blk(live->blk_def, live, live->cur_block), idx);
   BITSET_SET(live_blk(live->blk_defout, live, live->cur_block), idx);

   live->start[idx] = MIN2(live->start[idx], live->cur_ip);
   live->end[idx] = MAX2(live->end[idx], live->cur_ip);
   return true;
}

/* Per-block def/use sets and per-def instruction intervals (local extent only). */
static void
ssa_live_setup(struct live_ctx *live)
{
   unsigned current_insn_position = 0;
   nir_foreach_block(block, live->exec->impl) {
      live->cur_block = block->index;
      live->blk_start[block->index] = current_insn_position;

      nir_foreach_instr(instr, block) {
         live->cur_ip = current_insn_position;

         /* decl_reg's def is the exempt reg handle; skip the whole instr. */
         if (!(instr->type == nir_instr_type_intrinsic &&
               nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_decl_reg)) {
            nir_foreach_src(instr, live_mark_use, live);
            nir_foreach_def(instr, live_mark_def, live);
         }
         current_insn_position++;
      }

      live->blk_end[block->index] = current_insn_position;

      /* The following if-condition is a block-boundary use, so it is not seen
       * by nir_foreach_src().  Mark it live explicitly, like nir_liveness does,
       * to keep its storage valid until eval_cond_mask reads it. */
      nir_if *nif = nir_block_get_following_if(block);

      if (nif) {
         live->cur_ip = current_insn_position;
         live_mark_use(&nif->condition, live);
      }
   }
}

/* Propagate def reachability forward, then liveness backward, extending SSA
 * intervals across CFG edges such as loop back-edges and barriers.
 */
static void
ssa_live_propagate(struct live_ctx *live)
{
   nir_function_impl *impl = live->exec->impl;
   const unsigned nblk = impl->num_blocks;

   nir_block_worklist wl;
   nir_block_worklist_init(&wl, nblk, NULL);

   nir_foreach_block(block, impl) {
      nir_block_worklist_push_tail(&wl, block);
   }

   /* Forward propagate. */
   while (!nir_block_worklist_is_empty(&wl)) {
      nir_block *block = nir_block_worklist_pop_head(&wl);
      for (int j = 0; j < ARRAY_SIZE(block->successors); j++) {
         nir_block *succ = block->successors[j];

         if (!succ || succ->index == nblk)
            continue;

         bool changed = false;

         for (unsigned w = 0; w < live->words; w++) {
            BITSET_WORD nd = live_blk(live->blk_defout, live, block->index)[w] &
                             ~live_blk(live->blk_defin, live, succ->index)[w];
            if (nd) {
               live_blk(live->blk_defin, live, succ->index)[w] |= nd;
               live_blk(live->blk_defout, live, succ->index)[w] |= nd;
               changed = true;
            }
         }
         if (changed)
            nir_block_worklist_push_tail(&wl, succ);
      }
   }

   nir_foreach_block(block, impl) {
      nir_block_worklist_push_head(&wl, block);
   }

   /* Backward propagate. */
   while (!nir_block_worklist_is_empty(&wl)) {
      nir_block *block = nir_block_worklist_pop_head(&wl);
      const unsigned b = block->index;

      for (unsigned idx = 0; idx < live->num; idx++) {
         if (BITSET_TEST(live->skip_reuse, idx))
            continue;

         /* Extend interval end on new liveout. */
         for (int j = 0; j < ARRAY_SIZE(block->successors); j++) {
            nir_block *succ = block->successors[j];

            if (!succ || succ->index == nblk)
               continue;

            bool s_in = BITSET_TEST(live_blk(live->blk_livein, live, succ->index), idx);
            bool b_out = BITSET_TEST(live_blk(live->blk_liveout, live, b), idx);

            if (s_in && !b_out) {
               if (BITSET_TEST(live_blk(live->blk_defout, live, b), idx))
                  live->end[idx] = MAX2(live->end[idx], live->blk_end[b]);

               BITSET_SET(live_blk(live->blk_liveout, live, b), idx);
            }
         }

         /* On new livein, push preds and extend interval start when the def reaches into this block. */
         bool use = BITSET_TEST(live_blk(live->blk_use, live, b), idx);
         bool lout = BITSET_TEST(live_blk(live->blk_liveout, live, b), idx);
         bool def = BITSET_TEST(live_blk(live->blk_def, live, b), idx);
         bool want_in = use || (lout && !def);

         if (want_in && !BITSET_TEST(live_blk(live->blk_livein, live, b), idx)) {
            BITSET_SET(live_blk(live->blk_livein, live, b), idx);

            if (BITSET_TEST(live_blk(live->blk_defin, live, b), idx))
               live->start[idx] = MIN2(live->start[idx], live->blk_start[b]);

            nir_foreach_pred(pred, block) {
               nir_block_worklist_push_tail(&wl, pred);
            }
         }
      }
   }

   nir_block_worklist_fini(&wl);
}

/* Linear scan over the interval IPs assigning a storage offset to each SSA def,
 * reusing slots through per-size free lists.  Allocation for a given IP happens
 * before freeing at that IP, so a slot dying on an instruction is never reused
 * by that same instruction's dst (avoids src/dst aliasing in an evaluator).
 */
static uint32_t
ssa_live_allocate(struct live_ctx *L, uint32_t base, void *ctx)
{
   struct util_dynarray buckets;
   util_dynarray_init(&buckets, ctx);

   uint32_t next = base;
   uint32_t total_ip = 0;
   for (unsigned idx = 0; idx < L->num; idx++) {
      if (!BITSET_TEST(L->skip_reuse, idx) && L->start[idx] <= L->end[idx])
         total_ip = MAX2(total_ip, L->end[idx] + 1);
   }

   for (uint32_t ip = 0; ip < total_ip; ip++) {
      /* Allocate defs starting at this IP. */
      for (unsigned idx = 0; idx < L->num; idx++) {
         if (BITSET_TEST(L->skip_reuse, idx) || L->start[idx] != ip ||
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
         if (BITSET_TEST(L->skip_reuse, idx) || L->end[idx] != ip ||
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

/* Assign storage offsets indexed by def->index.  Values are laid out as
 * component x lane, with registers repeating the layout per array element.
 * Registers keep unique slots; SSA defs are liveness-packed so non-overlapping
 * ranges can share storage.
 */
static void
create_storage(nir_exec *exec)
{
   nir_function_impl *impl = exec->impl;
   nir_index_ssa_defs(impl);
   nir_metadata_require(impl, nir_metadata_block_index);

   exec->ssa = ralloc_array(exec, uint32_t, impl->ssa_alloc);

   /* Registers: fixed unique slots, never reused (mutable / array / loop). */
   uint32_t next = 0;
   nir_foreach_reg_decl(decl, impl) {
      const unsigned bit_size = nir_intrinsic_bit_size(decl);
      assert((bit_size == 32 || bit_size == 64) && "nir_exec only supports 32/64-bit reg");

      const unsigned words = bit_size == 64 ? 2u : 1u;
      const unsigned ncomp = nir_intrinsic_num_components(decl);
      const unsigned nelem = MAX2(nir_intrinsic_num_array_elems(decl), 1);

      exec->ssa[decl->def.index] = next;
      next += NIR_EXEC_WAVESIZE * ncomp * nelem * words;
   }

   const uint32_t reg_words = next;

   void *ctx = ralloc_context(NULL);

   struct live_ctx live = {
      .exec = exec,
      .num = impl->ssa_alloc,
      .words = BITSET_WORDS(impl->ssa_alloc),
   };

   live.defs = rzalloc_array(ctx, nir_def *, live.num);
   live.start = ralloc_array(ctx, uint32_t, live.num);
   live.end = rzalloc_array(ctx, uint32_t, live.num);

   for (unsigned i = 0; i < live.num; i++) {
      live.start[i] = UINT32_MAX;
   }

   live.skip_reuse = rzalloc_array(ctx, BITSET_WORD, live.words);

   nir_foreach_reg_decl(decl, impl) {
      BITSET_SET(live.skip_reuse, decl->def.index);
   }

   const size_t blk_bits = (size_t)impl->num_blocks * live.words;

   live.blk_def = rzalloc_array(ctx, BITSET_WORD, blk_bits);
   live.blk_use = rzalloc_array(ctx, BITSET_WORD, blk_bits);

   live.blk_livein = rzalloc_array(ctx, BITSET_WORD, blk_bits);
   live.blk_liveout = rzalloc_array(ctx, BITSET_WORD, blk_bits);

   live.blk_defin = rzalloc_array(ctx, BITSET_WORD, blk_bits);
   live.blk_defout = rzalloc_array(ctx, BITSET_WORD, blk_bits);

   live.blk_start = rzalloc_array(ctx, uint32_t, impl->num_blocks);
   live.blk_end = rzalloc_array(ctx, uint32_t, impl->num_blocks);

   ssa_live_setup(&live);
   ssa_live_propagate(&live);
   next = ssa_live_allocate(&live, reg_words, ctx);

   exec->storage_size = next;

   ralloc_free(ctx);
}

nir_exec *
nir_exec_create(nir_shader *s,
                nir_exec_callbacks *callbacks,
                void *private_data)
{
   lower_nir(s);

   nir_exec *exec = ralloc(NULL, nir_exec);

   exec->s = s;
   exec->impl = nir_shader_get_entrypoint(s);
   exec->callbacks = callbacks;
   exec->private_data = private_data;
   exec->max_nesting = find_cf_list_max_nesting(exec->impl);

   create_storage(exec);
   bind_function(exec);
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

   /* Keep cursor stack pointers valid even when there is no if/loop nesting. */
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
