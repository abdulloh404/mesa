/*
 * Copyright 2025 Google, Inc.
 * SPDX-License-Identifier: MIT
 *
 * Convert bcsel with expensive branches to if/else control flow.
 *
 * This is conceptually the inverse of nir_opt_peephole_select. It finds
 * bcsel operations where at least one branch involves expensive ALU
 * (fdiv, fsqrt, etc.) and converts them to if/else control flow so that
 * only the taken branch's intermediates are live simultaneously.
 *
 * This reduces peak register pressure for blend shaders, which have a
 * very limited register file and cannot spill.
 */

#include "bifrost_compile.h"
#include "nir_builder.h"

/* Flags for pass_flags to track which chain(s) an instruction belongs to */
#define THEN_CHAIN (1u << 0)
#define ELSE_CHAIN (1u << 1)

/* Maximum instructions we'll move into a single branch */
#define MAX_CHAIN_INSTRS 128

static bool
is_expensive_alu_op(nir_op op)
{
   switch (op) {
   case nir_op_fdiv:
   case nir_op_frcp:
   case nir_op_fsqrt:
   case nir_op_frsq:
   case nir_op_flog2:
   case nir_op_fexp2:
   case nir_op_fpow:
   case nir_op_fsin:
   case nir_op_fcos:
   case nir_op_idiv:
   case nir_op_udiv:
   case nir_op_irem:
   case nir_op_umod:
      return true;
   default:
      return false;
   }
}

/*
 * Check if an SSA def is used only within a single chain. Multi-use defs
 * that feed into unrelated code cannot be moved into a branch.
 */
static bool
is_single_use_in_block(nir_def *def, nir_block *block)
{
   unsigned use_count = 0;

   nir_foreach_use(src, def) {
      if (nir_src_parent_instr(src)->block == block)
         use_count++;
      if (use_count > 1)
         return false;
   }

   return !nir_def_used_by_if(def);
}

/*
 * Recursively mark an SSA def's instruction and its in-block ALU
 * dependencies as belonging to a chain (THEN_CHAIN or ELSE_CHAIN).
 * Returns the count of expensive ALU operations found in the chain.
 *
 * Stop recursion at instructions with multiple in-block uses, as these
 * are likely shared with other code and cannot be moved into a branch.
 */
static unsigned
mark_chain(nir_def *def, nir_block *block, unsigned chain_flag)
{
   nir_instr *instr = nir_def_instr(def);

   if (instr->block != block)
      return 0;

   if (instr->type == nir_instr_type_phi)
      return 0;

   /* Don't mark load_const — constants are trivially rematerializable and
    * may be shared across bcsels after CSE. Marking them would cause
    * verify_exclusive to reject conversion due to external uses.
    */
   if (instr->type == nir_instr_type_load_const)
      return 0;

   /* Already visited for this chain */
   if (instr->pass_flags & chain_flag)
      return 0;

   /* Don't mark instructions with multiple in-block uses. These are shared
    * with other code (e.g. compositing, other bcsels) and moving them into
    * a branch would break those external consumers.
    */
   if (!is_single_use_in_block(def, block))
      return 0;

   instr->pass_flags |= chain_flag;

   unsigned cost = 0;

   if (instr->type == nir_instr_type_alu) {
      nir_alu_instr *alu = nir_instr_as_alu(instr);

      if (is_expensive_alu_op(alu->op))
         cost++;

      for (unsigned i = 0; i < nir_op_infos[alu->op].num_inputs; i++)
         cost += mark_chain(alu->src[i].src.ssa, block, chain_flag);
   }

   return cost;
}

/*
 * Verify that all instructions exclusively belonging to one chain have
 * all their uses within the same exclusive set or in the bcsel being
 * converted. An instruction is "exclusive" if its pass_flags == excl_flag
 * (belongs to only one chain, not shared).
 */
static bool
verify_exclusive(nir_block *block, unsigned excl_flag, nir_alu_instr *bcsel)
{
   nir_foreach_instr(instr, block) {
      if (instr->pass_flags != excl_flag)
         continue;

      nir_def *def = nir_instr_def(instr);
      if (!def)
         continue;

      nir_foreach_use(src, def) {
         nir_instr *use_instr = nir_src_parent_instr(src);
         if (use_instr == &bcsel->instr)
            continue;
         if (use_instr->pass_flags != excl_flag)
            return false;
      }

      /* Can't move if used as an if condition */
      if (nir_def_used_by_if(def))
         return false;
   }

   return true;
}

/*
 * Convert a single bcsel instruction to if/else + phi.
 */
static bool
convert_bcsel(nir_builder *b, nir_alu_instr *bcsel)
{
   /* if/else requires a scalar condition. Vector bcsels have per-component
    * conditions (e.g. softlight's per-channel comparison) and can't be
    * converted to control flow.
    */
   if (bcsel->src[0].src.ssa->num_components != 1)
      return false;

   nir_block *block = bcsel->instr.block;

   /* Clear pass_flags for all instructions in the block */
   nir_foreach_instr(instr, block)
      instr->pass_flags = 0;

   /* Mark dependency chains for both branches */
   unsigned then_cost = mark_chain(bcsel->src[1].src.ssa, block, THEN_CHAIN);
   unsigned else_cost = mark_chain(bcsel->src[2].src.ssa, block, ELSE_CHAIN);

   /* At least one branch must have expensive ALU */
   if (then_cost == 0 && else_cost == 0)
      return false;

   /* Mark the condition's chain as shared so it stays before the if */
   mark_chain(bcsel->src[0].src.ssa, block, THEN_CHAIN | ELSE_CHAIN);

   /* Verify that exclusive instructions can be safely moved */
   if (!verify_exclusive(block, THEN_CHAIN, bcsel))
      return false;
   if (!verify_exclusive(block, ELSE_CHAIN, bcsel))
      return false;

   /* Collect exclusive instructions to move before we split the block */
   nir_instr *then_instrs[MAX_CHAIN_INSTRS];
   nir_instr *else_instrs[MAX_CHAIN_INSTRS];
   unsigned then_count = 0, else_count = 0;

   nir_foreach_instr(instr, block) {
      if (instr == &bcsel->instr)
         break;
      if (instr->pass_flags == THEN_CHAIN) {
         if (then_count >= MAX_CHAIN_INSTRS)
            return false;
         then_instrs[then_count++] = instr;
      } else if (instr->pass_flags == ELSE_CHAIN) {
         if (else_count >= MAX_CHAIN_INSTRS)
            return false;
         else_instrs[else_count++] = instr;
      }
   }

   /* Nothing exclusive to move = no register pressure benefit */
   if (then_count == 0 && else_count == 0)
      return false;

   /* Build if/else structure. nir_push_if splits the block at the cursor:
    * instructions before the cursor stay in the original block, the bcsel
    * moves to a new block after the if/else.
    */
   b->cursor = nir_before_instr(&bcsel->instr);
   nir_if *nif = nir_push_if(b, bcsel->src[0].src.ssa);

   /* Prevent peephole_select from flattening this back to bcsel, since the
    * whole point is to reduce register pressure by not evaluating both
    * branches simultaneously.
    */
   nif->control = nir_selection_control_dont_flatten;

   /* Move then-exclusive instructions into the then block */
   for (unsigned i = 0; i < then_count; i++) {
      nir_instr_remove(then_instrs[i]);
      nir_builder_instr_insert(b, then_instrs[i]);
   }

   /* Resolve the then-value (creates MOV if swizzle needed) */
   nir_def *then_val = nir_ssa_for_alu_src(b, bcsel, 1);

   nir_push_else(b, NULL);

   /* Move else-exclusive instructions into the else block */
   for (unsigned i = 0; i < else_count; i++) {
      nir_instr_remove(else_instrs[i]);
      nir_builder_instr_insert(b, else_instrs[i]);
   }

   /* Resolve the else-value */
   nir_def *else_val = nir_ssa_for_alu_src(b, bcsel, 2);

   nir_pop_if(b, NULL);

   /* Create phi to merge branch results and replace the bcsel */
   nir_def *phi = nir_if_phi(b, then_val, else_val);
   nir_def_replace(&bcsel->def, phi);

   return true;
}

static bool
process_block(nir_builder *b, nir_block *block)
{
   nir_foreach_instr_reverse_safe(instr, block)
   {
      if (instr->type != nir_instr_type_alu)
         continue;

      nir_alu_instr *alu = nir_instr_as_alu(instr);
      if (!nir_op_is_selection(alu->op))
         continue;

      if (convert_bcsel(b, alu)) {
         /* Block was split by if insertion; must restart iteration */
         return true;
      }
   }

   return false;
}

static bool
opt_bcsel_to_if_impl(nir_function_impl *impl)
{
   bool progress = false;
   nir_builder b = nir_builder_create(impl);

   /* Each conversion splits a block, so restart iteration after each one */
   bool changed;
   do {
      changed = false;
      nir_foreach_block(block, impl)
      {
         if (process_block(&b, block)) {
            changed = true;
            progress = true;
            break;
         }
      }
   } while (changed);

   return nir_progress(progress, impl, nir_metadata_none);
}

bool
bi_opt_bcsel_to_if(nir_shader *shader)
{
   bool progress = false;

   nir_foreach_function_impl(impl, shader) {
      if (opt_bcsel_to_if_impl(impl))
         progress = true;
   }

   return progress;
}
