/* Copyright 2026 Valve Corporation
 * SPDX-License-Identifier: MIT
 */

/* This implements a conservative detection of spin loops that read memory.
 *
 * The pass flags loops whose breaks may depend on a value polled from memory
 * by an atomic or volatile read. It also conservatively returns true for
 * non-trivial cases such as function calls, halts, and aborts. Returns, copy
 * derefs, atomic counter ops, and continue constructs are expected to be
 * lowered.
 *
 * Let:
 * - MemVolatileRead = a used, non-reorderable global, SSBO, or image read
 *   performed by a volatile load, atomic load, or atomic intrinsic
 * - OtherRead = any recognized non-reorderable read that is not MemVolatileRead
 * - Write = any recognized store or atomic intrinsic
 *
 * It returns true for a loop if:
 * - its terminator depends on MemVolatileRead, OR
 * - its terminator depends on OtherRead, and the loop contains at least one
 *   MemVolatileRead and Write
 *
 * Additionally, it conservatively returns true if:
 * - any loop contains a function call, OR
 * - any loop contains both MemVolatileRead and halt or abort including its
 *   nested loops, OR
 * - the DFS recursion reaches the maximum allowed depth
 *
 * A more accurate algorithm that's possible to do in NIR but with more
 * overhead would be:
 *
 * A loop may be a spin loop polling memory if:
 * - the loop contains a volatile or atomic read from memory type A
 * - its terminator depends on a read from memory type B
 * - A == B or the loop forwards any number of values between any number of
 *   pairs of memory types such that there is a path from A to B by walking
 *   the graph of such memory type pairs.
 *
 * The last condition covers the case where a volatile read value is stored
 * somewhere (e.g. shared memory) and a loop terminator reads only that.
 */

#include "nir.h"

typedef enum {
   mem_type_mem_volatile_read = BITFIELD_BIT(0),
   mem_type_other_read        = BITFIELD_BIT(1),
   mem_type_any_write         = BITFIELD_BIT(2),
   mem_type_all_reads         = mem_type_mem_volatile_read | mem_type_other_read,
} mem_types;

static bool
is_instr_before_loop(nir_loop *loop, nir_instr *instr)
{
   return instr->block->index < nir_loop_first_block(loop)->index;
}

static mem_types
classify_intrinsic(nir_intrinsic_instr *intr)
{
   mem_types result = 0;

   if (nir_intrinsic_can_reorder(intr))
      return 0;

   bool external_memory = false;
   bool other_memory = false;

   assert(!strstr(nir_intrinsic_infos[intr->intrinsic].name,
                  "atomic_counter") && "atomic counter ops not lowered");

   /* Classify the memory opcode. */
   switch (intr->intrinsic) {
   case nir_intrinsic_load_global:
   case nir_intrinsic_load_global_2x32:
   case nir_intrinsic_load_global_amd:
   case nir_intrinsic_load_ssbo:
   case nir_intrinsic_bindless_image_load:
   case nir_intrinsic_bindless_image_sparse_load:
   case nir_intrinsic_image_deref_load:
   case nir_intrinsic_image_deref_sparse_load:
   case nir_intrinsic_image_heap_load:
   case nir_intrinsic_image_heap_sparse_load:
   case nir_intrinsic_image_load:
   case nir_intrinsic_image_sparse_load:
   case nir_intrinsic_load_global_transpose_amd:
      external_memory = true;
      break;

   case nir_intrinsic_load_shared:
   case nir_intrinsic_store_shared:
   case nir_intrinsic_load_shared2_amd:
   case nir_intrinsic_store_shared2_amd:
   case nir_intrinsic_shared_atomic:
   case nir_intrinsic_shared_atomic_swap:
   case nir_intrinsic_load_scratch:
   case nir_intrinsic_store_scratch:
   case nir_intrinsic_load_reg:
   case nir_intrinsic_store_reg:
   case nir_intrinsic_load_reg_indirect:
   case nir_intrinsic_store_reg_indirect:
      other_memory = true;
      break;

   case nir_intrinsic_load_deref:
   case nir_intrinsic_store_deref:
   case nir_intrinsic_deref_atomic:
   case nir_intrinsic_deref_atomic_swap: {
      const nir_deref_instr *deref  = nir_src_as_deref(intr->src[0]);

      if (nir_deref_mode_may_be(deref, nir_var_mem_global | nir_var_mem_ssbo))
         external_memory = true;

      if (nir_deref_mode_may_be(deref,
                                nir_var_mem_shared | nir_var_shader_temp |
                                nir_var_function_temp))
         other_memory = true;
      break;
   }

   case nir_intrinsic_copy_deref:
   case nir_intrinsic_memcpy_deref:
      UNREACHABLE("should have been lowered");

   default:
      external_memory = nir_intrinsic_writes_external_memory(intr);
      break;
   }

   if (!external_memory && !other_memory)
      return 0;

   bool has_dest = nir_intrinsic_infos[intr->intrinsic].has_dest;
   bool def_is_used = has_dest && !nir_def_is_unused(&intr->def);

   if (def_is_used) {
      if (external_memory &&
          (nir_intrinsic_has_atomic_op(intr) ||
           (nir_intrinsic_has_access(intr) &&
            nir_intrinsic_access(intr) & (ACCESS_VOLATILE | ACCESS_ATOMIC))))
         result |= mem_type_mem_volatile_read;
      else
         result |= mem_type_other_read;
   }

   /* Atomics without uses are classified as writes. */
   if (!has_dest || nir_intrinsic_has_atomic_op(intr))
      result |= mem_type_any_write;

   return result;
}

/* For nir_foreach_src. */
#define VISIT_BREAK     false
#define VISIT_CONTINUE  true

/* For instr and loop pass_flags. */
#define VISIT_ENTERED   BITFIELD_BIT(0)

typedef struct {
   nir_loop *loop;            /* The input to walk_loop_exit_conditions. */
   mem_types read_mem_types;  /* The result. */
   unsigned recursion_depth;
} loop_walk_state;

static void
walk_loop_exit_conditions(nir_loop *loop, loop_walk_state *state);

static bool
walk_srcs_gather_read_mem_types(nir_src *src, void *_state)
{
   loop_walk_state *state = (loop_walk_state *)_state;
   nir_instr *instr = nir_def_instr(src->ssa);

   /* Ignore instructions outside the loop. */
   if (is_instr_before_loop(state->loop, instr))
      return VISIT_CONTINUE;

   /* Don't visit the same instruction twice. */
   if (instr->pass_flags & VISIT_ENTERED)
      return VISIT_CONTINUE;

   /* Prevent stack overflow. */
   if (state->recursion_depth >= 256) {
      /* Assume the worst case. */
      state->read_mem_types |= mem_type_mem_volatile_read;
      return VISIT_BREAK;
   }

   instr->pass_flags |= VISIT_ENTERED;

   /* Record the intrinsic read mem info. */
   if (instr->type == nir_instr_type_intrinsic) {
      state->read_mem_types |= classify_intrinsic(nir_instr_as_intrinsic(instr)) &
                               mem_type_all_reads;

      if (state->read_mem_types & mem_type_mem_volatile_read)
         return VISIT_BREAK;
   }

   /* Walk srcs. */
   state->recursion_depth++;
   bool result = nir_foreach_src(nir_def_instr(src->ssa),
                                 walk_srcs_gather_read_mem_types, state);

   /* Also traverse all phi conditions since they also affect the value. */
   if (result == VISIT_CONTINUE && instr->type == nir_instr_type_phi) {
      nir_cf_node *prev = nir_cf_node_prev(&instr->block->cf_node);
      bool is_if_phi = prev && prev->type == nir_cf_node_if;

      /* If prev exists and is a loop, this is a loop exit phi. If prev doesn't
       * exist and the block's parent is a loop, this is a loop header phi.
       *
       * Note that without LCSSA, a nested loop may have no loop exit phis,
       * in which case the exit condition walk for the nested loop must start
       * from a loop header phi.
       */
      nir_cf_node *could_be_loop = prev ? prev : instr->block->cf_node.parent;
      bool is_loop_phi = could_be_loop->type == nir_cf_node_loop;

      if (is_if_phi) {
         walk_srcs_gather_read_mem_types(&nir_cf_node_as_if(prev)->condition,
                                         state);
      } else if (is_loop_phi && could_be_loop != &state->loop->cf_node) {
         /* Walk all conditions guarding breaks of the nested loop. */
         walk_loop_exit_conditions(nir_cf_node_as_loop(could_be_loop), state);
      }
   }

   state->recursion_depth--;

   return state->read_mem_types & mem_type_mem_volatile_read ?
            VISIT_BREAK : VISIT_CONTINUE;
}

static nir_block *
nir_block_cf_tree_next_skip_nested_loops(nir_block *block)
{
   assert(block->impl->structured);
   nir_cf_node *cf_next = nir_cf_node_next(&block->cf_node);

   /* Skip nested loops, which are always followed by a block. */
   if (cf_next && cf_next->type == nir_cf_node_loop)
      return nir_cf_node_as_block(nir_cf_node_next(cf_next));

   return nir_block_cf_tree_next(block);
}

/* Loop exit conditions are conditions that guard breaks.
 *
 * The use-def graph is walked backwards from those conditions to see if they
 * are affected by memory reads.
 */
static void
walk_loop_exit_conditions(nir_loop *loop, loop_walk_state *state)
{
   /* Skip the walk if we have already done it because each walk visits
    * exactly the same conditions. This prevents visiting a nested loop twice.
    */
   if (loop->pass_flags & VISIT_ENTERED)
      return;

   loop->pass_flags |= VISIT_ENTERED;

   /* Walk the CF tree, skipping nested loops. */
   for (nir_block *block = nir_cf_node_cf_tree_first(&loop->cf_node);
        block != nir_cf_node_cf_tree_next(&loop->cf_node);
        block = nir_block_cf_tree_next_skip_nested_loops(block)) {
      if (!nir_block_ends_in_jump(block))
         continue;

      nir_jump_instr *jump = nir_instr_as_jump(nir_block_last_instr(block));

      /* Handling returns would require walking nested loops too. */
      assert(jump->type != nir_jump_return && "returns not lowered");
      assert(jump->type != nir_jump_continue && "continue constructs not lowered");

      if (jump->type != nir_jump_break)
         continue;

      /* Walk all conditions that guard the break. */
      for (nir_cf_node *node = block->cf_node.parent;
           node != &loop->cf_node; node = node->parent) {
         /* Since we skip nested loops and terminate at the outer "loop", all
          * CF nodes can only be ifs.
          */
         walk_srcs_gather_read_mem_types(&nir_cf_node_as_if(node)->condition,
                                         state);

         /* Don't continue if we have found a volatile read. */
         if (state->read_mem_types & mem_type_mem_volatile_read)
            return;
      }
   }
}

typedef struct {
   bool has_volatile_read;
   bool has_write;
   bool has_call;
   bool has_halt_or_abort;
} block_info;

/* If true is returned, no other blocks need to be gathered. */
static bool
gather_block(nir_block *block, bool find_hard_cases, block_info *info)
{
   nir_foreach_instr(instr, block) {
      if (find_hard_cases) {
         if (instr->type == nir_instr_type_call) {
            /* Don't continue. */
            info->has_call = true;
            return true;
         }

         if (instr->type == nir_instr_type_jump) {
            nir_jump_instr *jump = nir_instr_as_jump(instr);

            if (jump->type == nir_jump_halt || jump->type == nir_jump_abort)
               info->has_halt_or_abort = true;
         }
      }

      if (instr->type == nir_instr_type_intrinsic) {
         mem_types types = classify_intrinsic(nir_instr_as_intrinsic(instr));

         info->has_volatile_read |= !!(types & mem_type_mem_volatile_read);
         info->has_write |= !!(types & mem_type_any_write);
      }

      /* Don't continue if we have found enough. */
      if (!find_hard_cases && info->has_volatile_read && info->has_write)
         return true;
   }

   return false;
}

static bool
loop_has_volatile_read_and_store(nir_loop *loop)
{
   block_info info = {0};

   nir_foreach_block_in_cf_node(block, &loop->cf_node) {
      if (gather_block(block, false, &info))
         return info.has_volatile_read && info.has_write;
   }

   return false;
}

/* The caller is responsible for handling calls, halts, and aborts.
 * Pass flags are overwritten and nested spin loops require separate queries.
 * Only polling on external memory is conservatively detected.
 */
bool
nir_loop_may_have_spin_loop(nir_loop *loop)
{
   assert(!nir_loop_has_continue_construct(loop));

   nir_metadata_require(nir_cf_node_get_function(&loop->cf_node),
                        nir_metadata_block_index);

   /* Every loop walk must start from cleared pass flags. */
   nir_foreach_block_in_cf_node(block, &loop->cf_node) {
      nir_loop *nested_loop = nir_get_loop_from_first_loop_block(block);

      if (nested_loop)
         nested_loop->pass_flags = 0;

      nir_foreach_instr(instr, block) {
         instr->pass_flags = 0;
      }
   }

   loop_walk_state state = {
      .loop = loop,
   };

   walk_loop_exit_conditions(loop, &state);

   if (state.read_mem_types & mem_type_mem_volatile_read)
      return true;

   if (state.read_mem_types & mem_type_other_read &&
       loop_has_volatile_read_and_store(loop))
      return true;

   return false;
}

/* Return whether the shader may have a spin loop polling on memory. */
bool
nir_shader_may_have_spin_loop(const nir_shader *shader)
{
   nir_foreach_function_impl(impl, shader) {
      /* First gather information about the shader to see if we can exit early
       * or skip the more expensive work.
      */
      bool has_volatile_read = false;

      nir_foreach_outermost_loop(loop, impl) {
         block_info loop_info = {0};

         nir_foreach_block_in_cf_node(block, &loop->cf_node) {
            gather_block(block, true, &loop_info);

            /* These are more difficult cases. */
            if (loop_info.has_call ||
                (loop_info.has_volatile_read && loop_info.has_halt_or_abort))
               return true;
         }

         has_volatile_read |= loop_info.has_volatile_read;
      }

      if (!has_volatile_read)
         continue;

      nir_foreach_loop(loop, impl) {
         if (nir_loop_may_have_spin_loop(loop))
            return true;
      }
   }

   return false;
}
