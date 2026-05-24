/*
 * Copyright © 2016 Broadcom
 *
 * SPDX-License-Identifier: MIT
 * Authors:
 *    2016: Emma Anholt <emma@anholt.net>
 *    2026: yserrr <yserrr@naver.com>
 */

/** @file nir_exec.c
 *
 * NIR interpreter for softpipe and reference.
 * Walks NIR control flow using a per-lane mask
 * cursor and dispatches ALU/intrinsic/tex via callbacks.
 */
#include "nir_exec.h"
#include "util/macros.h"
#include "nir.h"
#include "nir_constant_expressions.h"
#include "nir_intrinsics.h"

struct storage_mapping_state {
   nir_exec *exec;
   uint32_t next;
};

#define EXEC_WAVE_TOP_LEFT     0
#define EXEC_WAVE_TOP_RIGHT    1
#define EXEC_WAVE_BOTTOM_LEFT  2
#define EXEC_WAVE_BOTTOM_RIGHT 3

#define EXEC_LANE_BIT(w) ((nir_exec_mask_t)(1u << (w)))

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
   assert(c->cond_sp < NIR_EXEC_MAX_NESTING);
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
   assert(c->loop_sp < NIR_EXEC_MAX_NESTING);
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
   for (int w = 0; w < NIR_EXEC_WAVESIZE; w++) {
      if (cond_val[w])
         out |= EXEC_LANE_BIT(w);
   }
   return out;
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

static void
exec_jump_instr(nir_exec *exec, nir_exec_state *state, nir_jump_instr *jump)
{
   switch (jump->type) {
   case nir_jump_break:
      exec_break(state);
      break;
   case nir_jump_continue:
      exec_continue(state);
      break;
   case nir_jump_return:
   case nir_jump_halt:
      exec_exit(state);
      break;

   case nir_jump_goto:
   case nir_jump_goto_if:
      /* Only structured CF reaches the executor. */
      UNREACHABLE("structured=true asserted in pre-pass");
   }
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
   c->current_instr = nir_block_first_instr(block);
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
      return enter_block(state, nir_cf_node_as_block(node));
   case nir_cf_node_if:
      return enter_if(state, nir_cf_node_as_if(node));
   case nir_cf_node_loop:
      return enter_loop(state, nir_cf_node_as_loop(node));
   case nir_cf_node_function:
      UNREACHABLE("function nested in function?");
   }
}

static void
exit_parent(nir_exec_state *state, nir_cf_node *parent)
{
   nir_exec_cursor *c = &state->cursor;

   switch (parent->type) {
   case nir_cf_node_if: {
      nir_if *if_node = nir_cf_node_as_if(parent);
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
      return;
   }
   case nir_cf_node_loop: {
      /* End of body;
       * nir_lower_continue_constructs has run, so no continue list.
       */
      nir_loop *loop = nir_cf_node_as_loop(parent);
      assert(!nir_loop_has_continue_construct(loop));
      assert(c->current_block == nir_loop_last_block(loop));
      back_edge(state, loop);
      return;
   }
   case nir_cf_node_function:
      /* end impl -> HALT set */
      state->status = NIR_EXEC_STATUS_HALT;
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

static void
exec_one_instr(nir_exec *exec, nir_exec_state *state)
{
   nir_exec_cursor *c = &state->cursor;
   nir_instr *instr = c->current_instr;

   switch (instr->type) {
   case nir_instr_type_alu:
      // exec_alu(exec, state, nir_instr_as_alu(instr));
      break;

   case nir_instr_type_intrinsic:
      // exec_intrinsic(exec, state, nir_instr_as_intrinsic(instr));
      break;

   case nir_instr_type_load_const:
      // exec_load_const(exec, state, nir_instr_as_load_const(instr));
      break;

   case nir_instr_type_tex:
      // exec_tex_instr(exec, state, nir_instr_as_tex(instr));
      break;

   case nir_instr_type_jump:
      exec_jump_instr(exec, state, nir_instr_as_jump(instr));
      break;

   /*  nir_convert_from_ssa -> no phi*/
   case nir_instr_type_phi:
   case nir_instr_type_call:
   case nir_instr_type_deref:
   case nir_instr_type_undef:
   case nir_instr_type_cmat_call:
      UNREACHABLE("unsupported instr type (should have been lowered)");
   }

   /* Advance to next instr in block (NULL if block end → triggers nav next iter) */
   c->current_instr = nir_instr_next(instr);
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

   nir_block *first = nir_start_block(exec->impl);
   c->current_cf_node = &first->cf_node;
   c->current_block = first;
   c->current_instr = nir_block_first_instr(first);

   state->status = NIR_EXEC_STATUS_CONTINUE;

   while (state->status == NIR_EXEC_STATUS_CONTINUE) {
      if (c->current_instr != NULL)
         exec_one_instr(exec, state);
      else
         step_next_block(state);
   }

   return state->status;
}

/* Storage mapping */
static bool
storage_count_cb(nir_def *def, void *data)
{
   assert(def->bit_size == 32);

   struct storage_mapping_state *state = data;
   nir_exec *exec = state->exec;
   exec->ssa[def->index] = state->next;
   state->next += NIR_EXEC_WAVESIZE * def->num_components;
   return true;
}

/* SSA defs and register declarations share a single buffer
 * indexed by def->index.
 * Layout per entry:
 *   ssa def:  [comp0_lane0..3][comp1_lane0..3]...[compN_lane0..3]
 *   reg decl: same, repeated for each array element
 * The offset of every def is computed in source order
 * (exec->ssa[def->index] = base).
 * Runtime accesses look up that
 * base and add chan*NIR_EXEC_WAVESIZE, keeping load_reg / store_reg
 * uniform with normal SSA fetch paths.
 */
static void
exec_create_storage(nir_exec *exec)
{
   nir_index_ssa_defs(exec->impl);

   exec->ssa = ralloc_array(exec, uint32_t, exec->impl->ssa_alloc);
   struct storage_mapping_state state = {
      .exec = exec,
      .next = 0,
   };

   nir_foreach_block(block, exec->impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_intrinsic &&
             nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_decl_reg)
            continue;

         nir_foreach_def(instr, storage_count_cb, &state);
      }
   }

   nir_foreach_reg_decl(decl, exec->impl) {
      assert(nir_intrinsic_bit_size(decl) == 32 && "nir_exec only supports 32bit reg");
      unsigned ncomp = nir_intrinsic_num_components(decl);
      unsigned nelem = MAX2(nir_intrinsic_num_array_elems(decl), 1);
      exec->ssa[decl->def.index] = state.next;
      state.next += NIR_EXEC_WAVESIZE * ncomp * nelem;
   }

   exec->storage_size = state.next;
}

nir_exec *
nir_exec_create(nir_shader *s,
                nir_exec_callbacks *callbacks,
                nir_exec_option *option,
                void *private_data)
{
   nir_exec *exec = ralloc(NULL, nir_exec);

   exec->s = s;
   exec->impl = nir_shader_get_entrypoint(s);
   exec->callbacks = callbacks;
   exec->private_data = private_data;
   exec->option = option;

   exec_create_storage(exec);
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
   return state;
}

void
nir_exec_destroy_state(nir_exec_state *state)
{
   ralloc_free(state);
}
