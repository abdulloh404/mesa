/*
 * Copyright (C) 2026 Yang Siyuan
 * SPDX-License-Identifier: MIT
 */

#include "bi_builder.h"
#include "bi_test.h"
#include "compiler.h"

#include <gtest/gtest.h>

/* Tests for bi_out_of_ssa()'s handling of phis that were spilled to memory. */
class OutOfSSA : public testing::Test {
 protected:
   OutOfSSA()
   {
      mem_ctx = ralloc_context(NULL);
      b = bit_builder(mem_ctx);
      ctx = b->shader;
   }

   ~OutOfSSA()
   {
      ralloc_free(mem_ctx);
   }

   bi_index memory_slot(unsigned offset)
   {
      bi_index idx = bi_temp(ctx);
      idx.memory = true;
      idx.value = offset;
      return idx;
   }

   void *mem_ctx;
   bi_builder *b;
   bi_context *ctx;
};

TEST_F(OutOfSSA, SpilledPhiParallelCopy)
{
   /* entry -> merge <- back, with a swap of two spilled phis on the
    * backedge.  Lowering each phi as an independent load/store pair would
    * store the new A before loading the old A.
    */
   bi_block *back = bit_block(ctx);
   bi_block *merge = bit_block(ctx);
   bi_block *entry = bi_entry_block(ctx);

   bi_block_add_successor(entry, merge);
   bi_block_add_successor(back, merge);
   bi_block_add_successor(merge, back);

   bi_index slot_a = memory_slot(0);
   bi_index slot_b = memory_slot(4);
   bi_index slot_c = memory_slot(8);

   bi_builder mb = bi_init_builder(ctx, bi_after_block(merge));

   /* Independent phi: its source does not alias any destination, so it must
    * stay a materialize+store pair rather than being preloaded.
    */
   bi_instr *phi_c = bi_phi_to(&mb, slot_c, 2);
   phi_c->src[0] = bi_imm_u32(30);
   phi_c->src[1] = memory_slot(64);
   phi_c->table = 1;

   bi_instr *phi_a = bi_phi_to(&mb, slot_a, 2);
   phi_a->src[0] = bi_imm_u32(10);
   phi_a->src[1] = slot_b;
   phi_a->table = 1;

   bi_instr *phi_b = bi_phi_to(&mb, slot_b, 2);
   phi_b->src[0] = bi_imm_u32(20);
   phi_b->src[1] = slot_a;
   phi_b->table = 1;

   bi_out_of_ssa(ctx);

   unsigned blocks_with_loads = 0;

   bi_foreach_block(ctx, blk) {
      unsigned loads = 0, stores = 0;
      bool seen_store = false;
      bool independent_adjacent = false;
      unsigned prev_op = ~0u;
      unsigned prev_load_off = ~0u;

      bi_foreach_instr_in_block(blk, I) {
         if (I->op == BI_OPCODE_LOAD_I32 && I->seg == BI_SEG_TL) {
            /* All aliasing sources must be materialized before any
             * destination is clobbered.
             */
            EXPECT_FALSE(seen_store) << "spilled phi load after store";
            prev_load_off = I->src[0].value;
            loads++;
         } else if (I->op == BI_OPCODE_STORE_I32 && I->seg == BI_SEG_TL) {
            stores++;
            seen_store = true;

            /* slot_c is the independent phi: its source (slot 64) does not
             * alias any destination, so it must be loaded immediately before
             * its store instead of in the preload phase.
             */
            if (I->src[1].type == BI_INDEX_CONSTANT && I->src[1].value == 8) {
               independent_adjacent =
                  (prev_op == BI_OPCODE_LOAD_I32 && prev_load_off == 64);
            }
         }

         prev_op = I->op;
      }

      if (loads) {
         EXPECT_EQ(loads, 3);
         EXPECT_EQ(stores, 3);
         EXPECT_TRUE(independent_adjacent);
         blocks_with_loads++;
      }
   }

   EXPECT_EQ(blocks_with_loads, 1);
}

TEST_F(OutOfSSA, SpilledPhiPartialOverlap)
{
   /* A two-word phi at slot 0 and a one-word phi at slot 16.  On the loop
    * backedge, the two-word source starts before the one-word destination
    * and partially overlaps it, while the one-word source starts inside the
    * two-word destination.  Both sources must be loaded before either
    * destination is stored.
    */
   bi_block *back = bit_block(ctx);
   bi_block *merge = bit_block(ctx);
   bi_block *entry = bi_entry_block(ctx);

   bi_block_add_successor(entry, merge);
   bi_block_add_successor(back, merge);
   bi_block_add_successor(merge, back);

   bi_builder mb = bi_init_builder(ctx, bi_after_block(merge));

   bi_instr *phi_wide = bi_phi_to(&mb, memory_slot(0), 2);
   phi_wide->src[0] = bi_imm_u32(10);
   phi_wide->src[1] = memory_slot(12);
   phi_wide->table = 2;

   bi_instr *phi_narrow = bi_phi_to(&mb, memory_slot(16), 2);
   phi_narrow->src[0] = bi_imm_u32(20);
   phi_narrow->src[1] = memory_slot(4);
   phi_narrow->table = 1;

   bi_out_of_ssa(ctx);

   unsigned blocks_with_loads = 0;

   bi_foreach_block(ctx, blk) {
      unsigned loads = 0, stores = 0;
      bool seen_store = false;
      bool loaded_wide = false, loaded_narrow = false;
      bool stored_wide = false, stored_narrow = false;

      bi_foreach_instr_in_block(blk, I) {
         if (I->seg != BI_SEG_TL)
            continue;

         if (I->op == BI_OPCODE_LOAD_I64 || I->op == BI_OPCODE_LOAD_I32) {
            EXPECT_FALSE(seen_store) << "spilled phi load after store";

            if (I->op == BI_OPCODE_LOAD_I64 && I->src[0].value == 12)
               loaded_wide = true;
            else if (I->op == BI_OPCODE_LOAD_I32 && I->src[0].value == 4)
               loaded_narrow = true;
            else
               ADD_FAILURE() << "unexpected spilled phi load";

            loads++;
         } else if (I->op == BI_OPCODE_STORE_I64 ||
                    I->op == BI_OPCODE_STORE_I32) {
            if (I->op == BI_OPCODE_STORE_I64 && I->src[1].value == 0)
               stored_wide = true;
            else if (I->op == BI_OPCODE_STORE_I32 && I->src[1].value == 16)
               stored_narrow = true;
            else
               ADD_FAILURE() << "unexpected spilled phi store";

            stores++;
            seen_store = true;
         }
      }

      if (loads) {
         EXPECT_EQ(loads, 2);
         EXPECT_EQ(stores, 2);
         EXPECT_TRUE(loaded_wide);
         EXPECT_TRUE(loaded_narrow);
         EXPECT_TRUE(stored_wide);
         EXPECT_TRUE(stored_narrow);
         blocks_with_loads++;
      }
   }

   EXPECT_EQ(blocks_with_loads, 1);
}
