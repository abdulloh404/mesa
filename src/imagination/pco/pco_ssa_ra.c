/*
 * Copyright © 2026 Imagination Technologies Ltd.
 * Based on code from:
 * Copyright 2026 Intel Corporation
 * Copyright 2021 Alyssa Rosenzweig
 * SPDX-License-Identifier: MIT
 */

#include "pco_internal.h"
#include "pco_builder.h"
#include "pco_ops.h"
#include "util/bitset.h"
#include "util/macros.h"
#include "util/sparse_bitset.h"
#include "util/u_dynarray.h"

struct phi_web_node {
   /* Parent index, or circular for root */
   unsigned parent;

   /* If root, assigned register, or ~0 if no register assigned. */
   pco_ref reg;

   /* Rank, at most log2(n) so need ~5-bits */
   uint8_t rank;
};
/* TODO: packing? */

static unsigned phi_web_find(struct phi_web_node *web, pco_ref ref)
{
   assert(pco_ref_is_ssa(ref));
   unsigned x = ref.val;
   if (web[x].parent == x) {
      /* Root */
      return x;
   } else {
      /* Search up the tree */
      unsigned root = x;
      while (web[root].parent != root)
         root = web[root].parent;

      /* Compress path. Second pass ensures O(1) memory usage. */
      while (web[x].parent != x) {
         unsigned temp = web[x].parent;
         web[x].parent = root;
         x = temp;
      }

      return root;
   }
}

static void phi_web_union(struct phi_web_node *web, pco_ref a, pco_ref b)
{
   assert(pco_ref_is_ssa(a) && pco_ref_is_ssa(b));
   unsigned x = phi_web_find(web, a);
   unsigned y = phi_web_find(web, b);

   if (x == y)
      return;

   /* Union-by-rank: ensure x.rank >= y.rank */
   if (web[x].rank < web[y].rank) {
      SWAP(x, y);
   }

   web[y].parent = x;

   /* Increment rank if necessary */
   if (web[x].rank == web[y].rank) {
      web[x].rank++;
   }
}

struct pco_ra_state {
   pco_func *func;
   pco_block *block;
   unsigned num_regs;

   /**
    * Global mapping from SSA index -> temp.
    */
   pco_ref *global_reg_for_index;
   BITSET_WORD *visited;

   /**
    * Block local mapping that can be shuffled.
    */
   pco_ref *reg_for_index;

   /**
    * Block local mapping from reg to index.
    */
   pco_ref *index_for_reg;

   pco_ref ref;

   BITSET_WORD *used_regs;

   struct phi_web_node *phi_web;
};

static unsigned reserved_size(pco_func *func)
{
   return pco_ref_is_null(func->emc) ? 0 : 1;
}

static bool can_early_kill(pco_instr *I)
{
   /* Instructions with repeat > 1 can not early kill srcs */
   if (pco_instr_has_rpt(I) && pco_instr_get_rpt(I) > 1)
      return false;

   /* Counts indexed by pco_ref_get_comps(ref) - 1. */
   unsigned counts[16] = { 0 };
   bool scalar_only = true;

   pco_foreach_instr_dest_ssa (dest, I) {
      unsigned chans = pco_ref_get_chans(*dest);
      scalar_only &= chans < 2;

      /* If we encounter a destination with any more components than we are
       * counting then ignore it and assume we can not early kill.
       */

      if (chans > ARRAY_SIZE(counts))
         return false;

      counts[chans - 1]++;
   }

   /* Scalar destinations are never constrained. */
   if (scalar_only)
      return true;

   pco_foreach_instr_src_ssa (src, I) {
      if (src->kill) {
         unsigned remaining = pco_ref_get_chans(*src);
         for (unsigned i = ARRAY_SIZE(counts); i; i--) {
            while (remaining >= i && counts[i - 1]) {
               remaining -= i;
               counts[i - 1]--;
            }
         }
      }
   }

   /* We can still early kill even if counts[0] > 1 since non vector dests
    * never get shuffled.
    */
   for (unsigned i = 1; i < ARRAY_SIZE(counts); i++) {
      if (counts[i])
         return false;
   }

   return true;
}

static unsigned calc_register_demand(pco_func *func)
{
   /* Calculate demand at the start of each block based on live-in, then update
    * for each instruction processed. Calculate rolling maximum.
    */
   unsigned max_demand = 0;

   /* Keep track of SSA sizes for updating demand from live ins */
   unsigned chans[func->next_ssa];
   memset(chans, 0, sizeof(chans));

   pco_foreach_instr_in_func (I, func) {
      pco_foreach_instr_dest_ssa (dest, I) {
         chans[dest->val] = pco_ref_get_chans(*dest);
      }
   }

   pco_foreach_block_in_func (block, func) {
      unsigned demand = reserved_size(func);

      /* Everything live-in */
      U_SPARSE_BITSET_FOREACH_SET(&block->live_in, i)
      {
         /* TODO: variable width */
         assert(chans[i]);
         demand += chans[i];
      }

      max_demand = MAX2(demand, max_demand);

      pco_foreach_instr_in_block (I, block) {
         /* Phis happen in parallel and are already accounted for in the live-in
          * set, just skip them so we don't double count.
          */
         if (I->op == PCO_OP_PHI)
            continue;

         I->can_early_kill = can_early_kill(I);

         /* Make destinations live */
         pco_foreach_instr_dest_ssa (d, I) {
            demand += pco_ref_get_chans(*d);
         }

         if (!I->can_early_kill)
            max_demand = MAX2(demand, max_demand);

         /* Collect killed sources */
         pco_foreach_instr_src (s, I) {
            if (!s->kill)
               continue;

            demand -= pco_ref_get_chans(*s);
         }

         if (I->can_early_kill)
            max_demand = MAX2(demand, max_demand);
      }
   }

   return max_demand;
}

static bool
find_regs_simple(struct pco_ra_state *state, pco_ref ref, unsigned *out)
{
   unsigned count = pco_ref_get_chans(ref);
   for (unsigned reg = 0; (reg + count) <= state->num_regs; reg++) {
      if (!BITSET_TEST_COUNT(state->used_regs, reg, count)) {
         *out = reg;
         return true;
      }
   }

   return false;
}

static pco_ref ssa_to_temp(pco_ref ref, unsigned temp)
{
   assert(pco_ref_is_ssa(ref));
   ref.type = PCO_REF_TYPE_REG;
   ref.reg_class = PCO_REG_CLASS_TEMP;
   ref.val = temp;
   return ref;
}

static void set_reg(struct pco_ra_state *state, pco_ref ref, unsigned reg)
{
   assert(pco_ref_is_ssa(ref));
   assert(reg < state->num_regs && "regfile overflowed");
   unsigned nr = pco_ref_get_chans(ref);
   assert(!BITSET_TEST_COUNT(state->used_regs, reg, nr) && "interference");

   state->reg_for_index[ref.val] = ssa_to_temp(ref, reg);
   assert(state->reg_for_index[ref.val].val == reg);

   for (unsigned i = 0; i < nr; i++)
      state->index_for_reg[reg + i] = ref;

   BITSET_SET_COUNT(state->used_regs, reg, nr);

   state->func->temps = MAX2(state->func->temps, reg + nr);
}

static void assign_regs(struct pco_ra_state *state, pco_ref ref, unsigned reg)
{
   set_reg(state, ref, reg);
   
   struct phi_web_node *node =
      &state->phi_web[phi_web_find(state->phi_web, ref)];

   if (pco_ref_is_null(node->reg))
      node->reg = state->reg_for_index[ref.val];
}

static unsigned assign_regs_by_copying(struct pco_ra_state *state,
                                       pco_instr *I,
                                       pco_ref ref,
                                       struct util_dynarray *copy_srcs,
                                       struct util_dynarray *copy_dests)
{
   unsigned allocated =
      __bitset_count(state->used_regs, BITSET_WORDS(state->num_regs));

   /* There must be space somewhere */
   assert((state->num_regs - allocated) >= pco_ref_get_chans(ref) &&
          "No space left for index. Check demand calculations.");

   /* TODO: use round robin heuristics.
    * Currently this is just a super simple loop that evicts. on first open slot
    */
   pco_ref to_alloc[16] = { 0 };
   unsigned stack_next = 0;
#define push_evicted(e)                          \
   do {                                          \
      to_alloc[stack_next++] = e;                \
      assert(stack_next < ARRAY_SIZE(to_alloc)); \
   } while (0)

#define pop_evicted() (to_alloc[--stack_next])

   push_evicted(ref);

   while (stack_next) {
      pco_ref next = pop_evicted();
      unsigned nr = pco_ref_get_chans(next);

      unsigned i = 0;
      while (i <= (state->num_regs - nr)) {
         if (!BITSET_TEST(state->used_regs, i))
            break;
         i++;
      }

      unsigned start = i;
      unsigned end = i + nr;
      /* evict whatever is in our path */
      for (i++; i < end; i++) {
         if (BITSET_TEST(state->used_regs, i)) {
            pco_ref index = state->index_for_reg[i];
            BITSET_CLEAR_COUNT(state->used_regs, i,
                               pco_ref_get_chans(index));
            push_evicted(index);
         }
      }

      assert(!BITSET_TEST_COUNT(state->used_regs, start, nr));

      pco_ref cur_reg = state->reg_for_index[next.val];
      set_reg(state, next, start);
      pco_ref new_reg = state->reg_for_index[next.val];
      if (next.val != ref.val) {
         for (unsigned i = 0; i < nr; i++) {
            util_dynarray_append(copy_srcs,
                                 pco_ref_chans(pco_ref_offset(cur_reg, i), 1));
            util_dynarray_append(copy_dests,
                                 pco_ref_chans(pco_ref_offset(new_reg, i), 1));
         }
      }
   }

#undef push_evicted
#undef pop_evicted

   return state->reg_for_index[ref.val].val;
}

static unsigned find_regs(struct pco_ra_state *state, pco_instr *I, pco_ref ref)
{
   unsigned reg;

   if (find_regs_simple(state, ref, &reg)) {
      return reg;
   } else {
      assert(I->op != PCO_OP_PHI);
      /* If we could early kill we should have been able to trivially allocate
       * from the killed sources. Shuffling now could interfere with source
       * allocations.
       */
      assert(!I->can_early_kill);

      struct util_dynarray copy_srcs = UTIL_DYNARRAY_INIT;
      struct util_dynarray copy_dests = UTIL_DYNARRAY_INIT;
      reg = assign_regs_by_copying(state, I, ref, &copy_srcs, &copy_dests);

      unsigned num_srcs = util_dynarray_num_elements(&copy_srcs, pco_ref);
      unsigned num_dests = util_dynarray_num_elements(&copy_srcs, pco_ref);
      assert(num_srcs == num_dests);

      pco_builder b = pco_builder_create(state->func, pco_cursor_before_instr(I));
      pco_par_copy(&b, num_dests, copy_dests.data, num_srcs, copy_srcs.data);
      util_dynarray_fini(&copy_srcs);
      util_dynarray_fini(&copy_dests);

      BITSET_CLEAR_COUNT(state->used_regs, reg, pco_ref_get_chans(ref));
      return reg;
   }
}

static unsigned pick_regs(struct pco_ra_state *state, pco_instr *I, pco_ref ref)
{
   return find_regs(state, I, ref);
}

static void kill_src(struct pco_ra_state *state, pco_ref ref)
{
   assert(ref.kill);
   assert(pco_ref_is_ssa(ref));
   unsigned nr = pco_ref_get_chans(ref);
   pco_ref reg = state->reg_for_index[ref.val];
   assert(pco_ref_is_temp(reg));
   BITSET_CLEAR_COUNT(state->used_regs, reg.val, nr);
}

static void set_dests(struct pco_ra_state *state, pco_instr *I)
{
   pco_foreach_instr_dest_ssa (dest, I) {
      pco_ref ref = state->reg_for_index[dest->val];
      assert(!pco_ref_is_null(ref));
      *dest = ssa_to_temp(*dest, ref.val);
   }
}

static void set_srcs(struct pco_ra_state *state, pco_instr *I)
{
   assert(I->op != PCO_OP_PHI);

   pco_foreach_instr_src_ssa (src, I) {
      pco_ref ref = state->reg_for_index[src->val];
      assert(!pco_ref_is_null(ref));
      *src = ssa_to_temp(*src, ref.val);
   }
}

static void assign_reg_for_instr(struct pco_ra_state *state, pco_instr *I)
{
   if (I->can_early_kill) {
      pco_foreach_instr_src_ssa (s, I) {
         if (s->kill)
            kill_src(state, *s);
      }
   }

   pco_foreach_instr_dest_ssa (d, I) {
      assign_regs(state, *d, pick_regs(state, I, *d));
   }

   if (!I->can_early_kill) {
      pco_foreach_instr_src_ssa (s, I) {
         if (s->kill)
            kill_src(state, *s);
      }
   }

   if (I->op != PCO_OP_PHI)
      set_srcs(state, I);

   set_dests(state, I);
}

static void pco_block_ra(struct pco_ra_state *state, pco_block *block)
{
   state->block = block;

   BITSET_CLEAR_COUNT(state->used_regs, 0, state->num_regs);

   /* In functions that use control flow, reserve a register for the nesting
    * counter.
    */
   if (!pco_ref_is_null(state->func->emc)) {
      assert(pco_ref_is_temp(state->func->emc));
      assert(pco_ref_get_chans(state->func->emc) == 1);
      BITSET_SET(state->used_regs, state->func->emc.val);
      state->func->temps = MAX2(state->func->temps, 1);
   }

   U_SPARSE_BITSET_FOREACH_SET(&block->live_in, i)
   {
      pco_ref ref = state->global_reg_for_index[i];
      if (!pco_ref_is_null(ref)) {
         assert(pco_ref_is_temp(ref));
         unsigned chans = pco_ref_get_chans(ref);
         assert(!BITSET_TEST_COUNT(state->used_regs, ref.val, chans));
         BITSET_SET_COUNT(state->used_regs, ref.val, chans);
      }
      state->reg_for_index[i] = state->global_reg_for_index[i];
   }

   pco_foreach_instr_in_block (I, block) {
      assign_reg_for_instr(state, I);
   }

   struct util_dynarray copy_srcs = UTIL_DYNARRAY_INIT;
   struct util_dynarray copy_dests = UTIL_DYNARRAY_INIT;

   U_SPARSE_BITSET_FOREACH_SET(&block->live_out, i)
   {
      pco_ref global_ref = state->global_reg_for_index[i];
      pco_ref ref = state->reg_for_index[i];
      if (pco_ref_is_null(global_ref) && !pco_ref_is_null(ref)) {
         state->global_reg_for_index[i] = ref;
      } else if (!pco_ref_is_null(ref) &&
                 !pco_refs_are_equal(global_ref, ref, true)) {
         for (unsigned i = 0; i < pco_ref_get_chans(ref); i++) {
            util_dynarray_append(&copy_srcs,
               pco_ref_chans(pco_ref_offset(ref, i), 1));
            util_dynarray_append(&copy_dests,
               pco_ref_chans(pco_ref_offset(global_ref, i), 1));
         }
      }
   }

   pco_cursor cursor = pco_cursor_after_block(block);
   pco_foreach_instr_in_block_rev (I, block) {
      if (!I->cf)
         break;
      cursor = pco_cursor_before_instr(I);
   }
   pco_builder b = pco_builder_create(block->parent_func, cursor);
   unsigned num_srcs = util_dynarray_num_elements(&copy_srcs, pco_ref);
   unsigned num_dests = util_dynarray_num_elements(&copy_srcs, pco_ref);
   assert(num_srcs == num_dests);

   if (num_srcs)
      pco_par_copy(&b, num_dests, copy_dests.data, num_srcs, copy_srcs.data);

   util_dynarray_fini(&copy_srcs);
   util_dynarray_fini(&copy_dests);

   pco_foreach_block_succ(succ, block)
   {
      pco_foreach_instr_in_block (I, *succ) {
         /* TODO: would it be better to have separate pco_phi and pco_phi_src
          * instructions like jay?
          */
         if (I->op != PCO_OP_PHI)
            continue;

         pco_foreach_phi_src_in_instr (src, I) {
            if (src->pred != block)
               continue;

            if (pco_ref_is_ssa(src->ref)) {
               pco_ref reg = state->reg_for_index[src->ref.val];
               assert(!pco_ref_is_null(reg));
               src->ref = ssa_to_temp(src->ref, reg.val);
            }
         }
      }
   }
}

static void insert_parallel_copies(pco_block *block)
{
   bool any_succ = false;
   unsigned nr_phi = 0;

   pco_cursor cursor = pco_cursor_after_block(block);
   pco_foreach_instr_in_block_rev (I, block) {
      if (!I->cf)
         break;
      cursor = pco_cursor_before_instr(I);
   }
   pco_builder b = pco_builder_create(block->parent_func, cursor);

   pco_foreach_block_succ(succ, block)
   {
      assert(nr_phi == 0 && "control flow graph has a critical edge");

      pco_foreach_instr_in_block (I, *succ) {
         if (I->op != PCO_OP_PHI)
            continue;

         assert(!any_succ && "control flow graph has a critical edge");
         nr_phi += pco_ref_get_chans(I->dest[0]);
      }

      any_succ = true;

      if (nr_phi == 0)
         continue;

      pco_ref *dests = calloc(nr_phi, sizeof(pco_ref));
      pco_ref *srcs = calloc(nr_phi, sizeof(pco_ref));

      unsigned i = 0;

      pco_foreach_instr_in_block (I, *succ) {
         if (I->op != PCO_OP_PHI)
            continue;

         pco_ref dest = I->dest[0];
         pco_ref src = pco_ref_null();
         pco_foreach_phi_src_in_instr (phi_src, I) {
            if (phi_src->pred == block) {
               src = phi_src->ref;
            }
         }
         assert(!pco_ref_is_null(src));

         assert(pco_ref_is_reg(src) && pco_ref_is_reg(dest));

         for (unsigned c = 0; c < pco_ref_get_chans(dest); c++) {
            dests[i] = dest;
            srcs[i] = src;
            dests[i].val += c;
            srcs[i].val += c;
            srcs[i].chans = 0;
            dests[i].chans = 0;
            i++;
         }
      }

      pco_par_copy(&b, nr_phi, dests, nr_phi, srcs, .exec_cnd = block->exec_cnd);
   }
}

static void pco_func_ra(pco_func *func, unsigned max, unsigned opt)
{
   unsigned demand = calc_register_demand(func);

   if (PCO_DEBUG(RA_FORCE_SPILL) || demand > max) {
      // assert(!func->parent_shader->is_internal);

      // unsigned min_regs = 0;
      // pco_foreach_instr_in_func(I, func) {
      //    unsigned num_regs = 0;
      //    pco_foreach_instr_dest_ssa(dest, I)
      //       num_regs += pco_ref_get_chans(*dest);
      //    pco_foreach_instr_src_ssa(src, I)
      //       num_regs += pco_ref_get_chans(*src);

      //    min_regs = MAX2(min_regs, num_regs);
      // }

      // pco_ssa_spill(func, min_regs);
      
      assert(false && "spilling not yet implemented");
   }

   struct pco_ra_state state = {
      .num_regs = PCO_DEBUG(RA_DEMAND) ? MIN2(demand, max)
                                       : (demand < opt ? opt : max),
      .func = func,
   };

   linear_ctx *lin_ctx = linear_context(func->parent_shader);

   state.global_reg_for_index =
      linear_zalloc_array(lin_ctx, pco_ref, func->next_ssa);
   state.reg_for_index = linear_zalloc_array(lin_ctx, pco_ref, func->next_ssa);
   state.index_for_reg = linear_zalloc_array(lin_ctx, pco_ref, state.num_regs);

   state.used_regs = BITSET_LINEAR_ZALLOC(lin_ctx, state.num_regs);
   state.phi_web =
      linear_zalloc_array(lin_ctx, struct phi_web_node, func->next_ssa);

   for (unsigned i = 0; i < func->next_ssa; i++) {
      state.phi_web[i].parent = i;
   }

   pco_foreach_block_in_func (block, func) {
      pco_foreach_instr_in_block (I, block) {
         if (I->op != PCO_OP_PHI)
            continue;

         pco_foreach_phi_src_in_instr (s, I) {
            phi_web_union(state.phi_web, I->dest[0], s->ref);
         }
      }
   }

   pco_foreach_block_in_func (block, func)
      pco_block_ra(&state, block);

   linear_free_context(lin_ctx);

   pco_foreach_block_in_func (block, func)
      insert_parallel_copies(block);

   pco_foreach_instr_in_func_safe (I, func) {
      if (I->op == PCO_OP_PHI)
         pco_instr_delete(I);
   }

   pco_foreach_instr_in_func_safe (I, func) {
      if (I->op == PCO_OP_VEC) {
         pco_builder b = pco_builder_create(func, pco_cursor_before_instr(I));
         unsigned comps = pco_ref_get_chans(I->dest[0]);
         pco_ref dests[comps];
         pco_ref srcs[comps];
         for (unsigned i = 0; i < comps; i++) {
            dests[i] = pco_ref_offset(I->dest[0], i);
            dests[i].chans = 0;
         }
         unsigned i = 0;
         pco_foreach_instr_src (src, I) {
            for (unsigned comp = 0; comp < pco_ref_get_chans(*src); comp++) {
               srcs[i] = pco_ref_offset(*src, comp);
               srcs[i].chans = 0;
               i++;
            }
         }
         assert(i == comps);
         pco_par_copy(&b,
                      comps,
                      dests,
                      comps,
                      srcs,
                      .exec_cnd = pco_instr_get_exec_cnd(I));
         pco_instr_delete(I);
      } else if (I->op == PCO_OP_COMP) {
         pco_builder b = pco_builder_create(func, pco_cursor_before_instr(I));
         pco_ref src = I->src[0];
         src.val += pco_ref_get_imm(I->src[1]);
         src.chans = 0;
         pco_mov(&b, I->dest[0], src, .exec_cnd = I->parent_block->exec_cnd);
         pco_instr_delete(I);
      }
   }

   func->parent_shader->data.common.temps =
      MAX2(func->parent_shader->data.common.temps, func->temps) + 1;
}

/**
 * \brief Register allocation pass.
 *
 * \param[in,out] shader PCO shader.
 * \return True if the pass made progress.
 */
bool pco_ssa_ra(pco_shader *shader)
{
   unsigned max_temps = rogue_get_temps(shader->ctx->dev_info);
   unsigned opt_temps = rogue_get_optimal_temps(shader->ctx->dev_info);

   pco_foreach_func_in_shader (func, shader)
      pco_func_ra(func, max_temps, opt_temps);

   return true;
}
