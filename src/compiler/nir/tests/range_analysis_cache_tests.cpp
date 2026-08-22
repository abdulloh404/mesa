/*
 * Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "nir_test.h"
#include "nir_range_analysis.h"

/* The range analysis caches are keyed on nir_def::index, which is only unique
 * within a function impl. A result cached while analyzing one function must
 * not answer a query about a different def with the same index in another
 * function.
 */
class range_analysis_cache_test : public nir_test {
protected:
   range_analysis_cache_test()
      : nir_test::nir_test("range_analysis_cache_test")
   {
   }

   nir_function_impl *create_second_impl(unsigned first_def_index);

   static bool impl_has_alu_op(nir_function_impl *impl, nir_op op);
};

/* Creates a second function impl and pads it so that the next two defs built
 * in it get indices first_def_index - 1 and first_def_index.
 */
nir_function_impl *
range_analysis_cache_test::create_second_impl(unsigned first_def_index)
{
   nir_function *func = nir_function_create(b->shader, "other");
   nir_function_impl *other = nir_function_impl_create(func);
   nir_builder b2 = nir_builder_at(nir_before_impl(other));

   while (other->ssa_alloc + 1 < first_def_index)
      nir_undef(&b2, 1, 64);

   return other;
}

bool
range_analysis_cache_test::impl_has_alu_op(nir_function_impl *impl, nir_op op)
{
   nir_foreach_block(block, impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_alu &&
             nir_instr_as_alu(instr)->op == op)
            return true;
      }
   }

   return false;
}

TEST_F(range_analysis_cache_test, uub_cache_is_per_function_impl)
{
   /* main: (load & 0xff) < 0x100 is provably true and gets folded. */
   nir_def *a = nir_load_global(b, 1, 32, nir_undef(b, 1, 64));
   nir_def *bounded = nir_iand_imm(b, a, 0xff);
   nir_ult(b, bounded, nir_imm_int(b, 0x100));

   /* other: an unbounded load whose def index collides with 'bounded',
    * so a shared cache would claim it is also < 0x100.
    */
   nir_function_impl *other = create_second_impl(bounded->index);
   nir_builder b2 = nir_builder_at(nir_after_impl(other));

   nir_def *unbounded = nir_load_global(&b2, 1, 32, nir_undef(&b2, 1, 64));
   nir_ult(&b2, unbounded, nir_imm_int(&b2, 0x100));

   ASSERT_EQ(bounded->index, unbounded->index);

   nir_validate_shader(b->shader, NULL);

   nir_opt_uub_options opts = {};
   bool progress = false;
   NIR_PASS(progress, b->shader, nir_opt_uub, &opts);

   EXPECT_TRUE(progress);
   EXPECT_FALSE(impl_has_alu_op(b->impl, nir_op_ult));
   EXPECT_TRUE(impl_has_alu_op(other, nir_op_ult));
}

TEST_F(range_analysis_cache_test, num_lsb_zero_cache_is_per_function_impl)
{
   /* main: x << 4 has at least four zero low bits. */
   nir_def *a = nir_load_global(b, 1, 32, nir_undef(b, 1, 64));
   nir_def *aligned = nir_ishl_imm(b, a, 4);

   /* other: a load with no known alignment whose def index collides with
    * 'aligned', so a shared cache would claim it is 16-byte aligned too.
    */
   nir_function_impl *other = create_second_impl(aligned->index);
   nir_builder b2 = nir_builder_at(nir_after_impl(other));

   nir_def *unaligned = nir_load_global(&b2, 1, 32, nir_undef(&b2, 1, 64));

   ASSERT_EQ(aligned->index, unaligned->index);

   nir_validate_shader(b->shader, NULL);

   struct hash_table *numlsb_ht = _mesa_pointer_hash_table_create(NULL);

   /* Query in both orders: either one poisoning the other is a failure. */
   EXPECT_EQ(nir_def_num_lsb_zero(numlsb_ht, nir_get_scalar(aligned, 0)), 4u);
   EXPECT_EQ(nir_def_num_lsb_zero(numlsb_ht, nir_get_scalar(unaligned, 0)), 0u);

   nir_invalidate_range_analysis_cache(numlsb_ht);

   EXPECT_EQ(nir_def_num_lsb_zero(numlsb_ht, nir_get_scalar(unaligned, 0)), 0u);
   EXPECT_EQ(nir_def_num_lsb_zero(numlsb_ht, nir_get_scalar(aligned, 0)), 4u);

   _mesa_hash_table_destroy(numlsb_ht, NULL);
}

TEST_F(range_analysis_cache_test, invalidate_clears_every_impl_memo)
{
   nir_def *a = nir_load_global(b, 1, 32, nir_undef(b, 1, 64));
   nir_def *aligned = nir_ishl_imm(b, a, 4);

   nir_function_impl *other = create_second_impl(aligned->index);
   nir_builder b2 = nir_builder_at(nir_after_impl(other));

   nir_def *other_a = nir_load_global(&b2, 1, 32, nir_undef(&b2, 1, 64));
   nir_def *other_aligned = nir_ishl_imm(&b2, other_a, 2);

   nir_validate_shader(b->shader, NULL);

   struct hash_table *numlsb_ht = _mesa_pointer_hash_table_create(NULL);

   EXPECT_EQ(nir_def_num_lsb_zero(numlsb_ht, nir_get_scalar(aligned, 0)), 4u);
   EXPECT_EQ(nir_def_num_lsb_zero(numlsb_ht, nir_get_scalar(other_aligned, 0)), 2u);
   EXPECT_EQ(_mesa_hash_table_num_entries(numlsb_ht), 2u);

   nir_invalidate_range_analysis_cache(numlsb_ht);

   /* The per-impl memos are emptied, but the impl keys are kept. */
   EXPECT_EQ(_mesa_hash_table_num_entries(numlsb_ht), 2u);
   hash_table_foreach(numlsb_ht, he)
      EXPECT_EQ(_mesa_hash_table_num_entries((struct hash_table *)he->data), 0u);

   EXPECT_EQ(nir_def_num_lsb_zero(numlsb_ht, nir_get_scalar(aligned, 0)), 4u);
   EXPECT_EQ(nir_def_num_lsb_zero(numlsb_ht, nir_get_scalar(other_aligned, 0)), 2u);

   _mesa_hash_table_destroy(numlsb_ht, NULL);
}
