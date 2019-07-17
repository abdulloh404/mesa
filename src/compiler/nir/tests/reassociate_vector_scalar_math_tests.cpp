/*
 * Copyright (c) 2019 Intel Corporation
 * SPDX-License-Identifier: MIT
 */
#include <gtest/gtest.h>
#include "nir.h"
#include "nir_builder.h"

enum modifier {
   no_modifier,
   neg_modifier,
   abs_modifier,
   neg_abs_modifier
};

class reassociate_vector_scalar_math_test : public ::testing::Test {
protected:
   reassociate_vector_scalar_math_test()
   {
      glsl_type_singleton_init_or_ref();

      static const nir_shader_compiler_options options = { };
      bld = nir_builder_init_simple_shader(MESA_SHADER_VERTEX, &options,
                                           "reassociation tests");

      v = nir_imm_vec4(&bld, -2.0, -1.0,  1.0,  2.0);
      s0 = nir_imm_float(&bld, 3.0f);
      s1 = nir_imm_float(&bld, 4.0f);
   }

   ~reassociate_vector_scalar_math_test()
   {
      ralloc_free(bld.shader);
      glsl_type_singleton_decref();
   }

   bool check_modifier(const nir_alu_instr *alu, unsigned src,
                       enum modifier mod)
   {
      const nir_alu_instr *const child =
         nir_src_as_alu_instr(alu->src[src].src);

      if (child == NULL)
         return mod == no_modifier;

      switch (mod) {
      case no_modifier:
         return child->op != nir_op_fneg &&
                child->op != nir_op_fabs &&
                child->op != nir_op_ineg &&
                child->op != nir_op_iabs;
      case neg_modifier:
         return (child->op == nir_op_fneg ||
                 child->op == nir_op_ineg) &&
                check_modifier(child, 0, no_modifier);
      case abs_modifier:
         return (child->op == nir_op_fabs ||
                 child->op == nir_op_iabs) &&
                check_modifier(child, 0, no_modifier);
      case neg_abs_modifier:
         return (child->op == nir_op_fneg ||
                 child->op == nir_op_ineg) &&
                check_modifier(child, 0, abs_modifier);
      }

      unreachable("cannot get here.");
   }

   void validate_expression(nir_op op, enum modifier v_modifier,
                            enum modifier s0_modifier,
                            enum modifier s1_modifier)
   {
      /* nir_opt_reassociate_vector_scalar_math will leave a bunch of extra MOV
       * instructions to do the swizzles.  Run copy propagation to eliminate
       * those extra moves.  That makes it much easier to verify the actual
       * result of the optimization.
       */
      nir_copy_prop(bld.shader);

      nir_block *const block = nir_impl_last_block(bld.impl);

      ASSERT_NE((void *) 0, block);

      nir_instr *const instr = nir_block_last_instr(block);

      ASSERT_NE((void *) 0, instr);
      ASSERT_EQ(nir_instr_type_alu, instr->type);

      nir_alu_instr *const outer_alu = nir_instr_as_alu(instr);

      EXPECT_EQ(op, outer_alu->op);

      const unsigned v_src =
         nir_src_num_components(outer_alu->src[0].src) == 1 ? 1 : 0;

      EXPECT_EQ(4, nir_src_num_components(outer_alu->src[v_src].src));
      EXPECT_EQ(1, nir_src_num_components(outer_alu->src[1 - v_src].src));

      EXPECT_TRUE(check_modifier(outer_alu, v_src, v_modifier));
      EXPECT_TRUE(check_modifier(outer_alu, 1 - v_src, no_modifier));

      nir_alu_instr *const inner_alu =
         nir_src_as_alu_instr(outer_alu->src[1 - v_src].src);

      ASSERT_NE((void *)0, inner_alu);
      EXPECT_EQ(op, inner_alu->op);
      EXPECT_EQ(1, nir_src_num_components(inner_alu->src[0].src));
      EXPECT_EQ(1, nir_src_num_components(inner_alu->src[1].src));

      if ((nir_op_infos[inner_alu->op].algebraic_properties &
           NIR_OP_IS_2SRC_COMMUTATIVE) != 0) {
         if (!check_modifier(inner_alu, 0, s0_modifier) ||
             !check_modifier(inner_alu, 1, s1_modifier)) {
            EXPECT_TRUE(check_modifier(inner_alu, 1, s0_modifier));
            EXPECT_TRUE(check_modifier(inner_alu, 0, s1_modifier));
         }
      } else {
         EXPECT_TRUE(check_modifier(inner_alu, 0, s0_modifier));
         EXPECT_TRUE(check_modifier(inner_alu, 1, s1_modifier));
      }
   }

   struct nir_builder bld;

   nir_def *v;
   nir_def *s0;
   nir_def *s1;

   const uint8_t xxxx[4] = { 0, 0, 0, 0 };
   const uint8_t xyzw[4] = { 0, 1, 2, 3 };
};

TEST_F(reassociate_vector_scalar_math_test, quantity_v_times_s0_times_s1)
{
   /* (v * s0) * s1 -> v * (s0 * s1) */
   nir_def *const inner = nir_fmul(&bld, v, s0);
   nir_def *const outer = nir_fmul(&bld, inner, s1);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fmul, no_modifier, no_modifier, no_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, quantity_v_plus_s0_plus_s1)
{
   /* (v + s0) + s1 -> v + (s0 + s1) */
   nir_def *const inner = nir_fadd(&bld, v, s0);
   nir_def *const outer = nir_fadd(&bld, inner, s1);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fadd, no_modifier, no_modifier, no_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, max_quantity_max_v_and_s0_and_s1)
{
   /* max(max(v, s0), s1) -> max(v, max(s0, s1)) */
   nir_def *const inner = nir_fmax(&bld, v, s0);
   nir_def *const outer = nir_fmax(&bld, inner, s1);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fmax, no_modifier, no_modifier, no_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, s0_times_quantity_v_times_s1)
{
   /* s0 * (v * s1) -> v * (s0 * s1) */
   nir_def *const inner = nir_fmul(&bld, v, s1);
   nir_def *const outer = nir_fmul(&bld, s0, inner);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fmul, no_modifier, no_modifier, no_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, s0_times_quantity_v_plus_s1)
{
   /* s0 * (v + s1) -> No change. */
   nir_def *const inner = nir_fadd(&bld, v, s1);
   nir_def *const outer = nir_fmul(&bld, s0, inner);

   (void) outer;

   EXPECT_FALSE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   EXPECT_FALSE(list_is_empty(&inner->uses));
}

TEST_F(reassociate_vector_scalar_math_test, s0_plus_quantity_v_times_s1)
{
   /* s0 + (v * s1) -> No change. */
   nir_def *const inner = nir_fmul(&bld, v, s1);
   nir_def *const outer = nir_fadd(&bld, s0, inner);

   (void) outer;

   EXPECT_FALSE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   EXPECT_FALSE(list_is_empty(&inner->uses));
}

TEST_F(reassociate_vector_scalar_math_test, s0_times_quantity_neg_v_times_s1)
{
   /* s0 * (-v * s1) -> -v * (s0 * s1) */
   nir_def *const inner = nir_fmul(&bld, nir_fneg(&bld, v), s1);
   nir_def *const outer = nir_fmul(&bld, s0, inner);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fmul, neg_modifier, no_modifier, no_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, s0_times_quantity_v_times_neg_s1)
{
   /* s0 * (v * -s1) -> v * (s0 * -s1) */
   nir_def *const inner = nir_fmul(&bld, v, nir_fneg(&bld, s1));
   nir_def *const outer = nir_fmul(&bld, s0, inner);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fmul, no_modifier, no_modifier, neg_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, neg_s0_times_quantity_v_times_s1)
{
   /* -s0 * (v * s1) -> v * (-s0 * s1) */
   nir_def *const inner = nir_fmul(&bld, v, s1);
   nir_def *const outer = nir_fmul(&bld, nir_fneg(&bld, s0), inner);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fmul, no_modifier, neg_modifier, no_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, s0_times_neg_quantity_v_times_s1)
{
   /* s0 * -(v * s1) -> No change.
    *
    * Per the FINISHME comment in nir_opt_reassociate_vector_scalar_math_impl,
    * the optimization is not clever enough to reassociate s1 * (abs(s2 * v))
    * to (fabs(s2) * s1) * fabs(v) or s1 + -(s2 + v) to (s1 + -s2) + -v
    */
   nir_def *const inner = nir_fmul(&bld, v, s1);
   nir_def *const outer = nir_fmul(&bld, s0, nir_fneg(&bld, inner));

   (void) outer;

   EXPECT_FALSE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   EXPECT_FALSE(list_is_empty(&inner->uses));
}

TEST_F(reassociate_vector_scalar_math_test, s0_times_quantity_abs_v_times_s1)
{
   /* s0 * (-v * s1) -> -v * (s0 * s1) */
   nir_def *const inner = nir_fmul(&bld, nir_fabs(&bld, v), s1);
   nir_def *const outer = nir_fmul(&bld, s0, inner);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fmul, abs_modifier, no_modifier, no_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, s0_times_quantity_v_times_abs_s1)
{
   /* s0 * (v * -s1) -> v * (s0 * -s1) */
   nir_def *const inner = nir_fmul(&bld, v, nir_fabs(&bld, s1));
   nir_def *const outer = nir_fmul(&bld, s0, inner);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fmul, no_modifier, no_modifier, abs_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, abs_s0_times_quantity_v_times_s1)
{
   /* -s0 * (v * s1) -> v * (-s0 * s1) */
   nir_def *const inner = nir_fmul(&bld, v, s1);
   nir_def *const outer = nir_fmul(&bld, nir_fabs(&bld, s0), inner);

   (void) outer;

   EXPECT_TRUE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   /* nir_opt_reassociate_vector_scalar_math will already remove the outer
    * expression, so the inner expression should have no uses.  Removing the
    * unused inner expression simplifies the validation code.
    */
   EXPECT_TRUE(list_is_empty(&inner->uses));
   nir_instr_remove(inner->parent_instr);

   validate_expression(nir_op_fmul, no_modifier, abs_modifier, no_modifier);
}

TEST_F(reassociate_vector_scalar_math_test, s0_times_abs_quantity_v_times_s1)
{
   /* s0 * -(v * s1) -> No change.
    *
    * Per the FINISHME comment in nir_opt_reassociate_vector_scalar_math_impl,
    * the optimization is not clever enough to reassociate s1 * (abs(s2 * v))
    * to (fabs(s2) * s1) * fabs(v) or s1 + -(s2 + v) to (s1 + -s2) + -v
    */
   nir_def *const inner = nir_fmul(&bld, v, s1);
   nir_def *const outer = nir_fmul(&bld, s0, nir_fabs(&bld, inner));

   (void) outer;

   EXPECT_FALSE(nir_opt_reassociate_vector_scalar_math(bld.shader));

   EXPECT_FALSE(list_is_empty(&inner->uses));
}
