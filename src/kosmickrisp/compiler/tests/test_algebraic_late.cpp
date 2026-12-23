/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 */

#include "tests/nir_test.h"

extern "C" {
#include "msl_private.h"
}

class msl_lower_algebraic_late_test : public nir_test {
protected:
   msl_lower_algebraic_late_test()
      : nir_test("msl_lower_algebraic_late_test")
   {
   }

   float eval(nir_def *def, nir_def *xx, float vx, nir_def *yy, float vy)
   {
      if (def == xx)
         return vx;
      if (def == yy)
         return vy;
      if (nir_def_is_const(def))
         return nir_def_as_load_const(def)->value[0].f32;

      nir_alu_instr *alu = nir_def_as_alu(def);
      const float a = eval(alu->src[0].src.ssa, xx, vx, yy, vy);
      if (alu->op == nir_op_fneg)
         return -a;
      EXPECT_EQ(alu->op, nir_op_fadd);
      volatile float sum = a + eval(alu->src[1].src.ssa, xx, vx, yy, vy);
      return sum;
   }

   /* What 1 - x * x - y * y gives after the pass */
   float z_squared(float x, float y, unsigned fp_math_ctrl, bool *progress)
   {
      nir_def *xx = nir_load_global(b, 1, 32, nir_imm_int64(b, 0));
      nir_def *yy = nir_load_global(b, 1, 32, nir_imm_int64(b, 4));
      b->fp_math_ctrl = fp_math_ctrl;
      /* nir_opt_algebraic has already lowered fsub here. */
      nir_def *zz = nir_fadd(b, nir_imm_float(b, 1.0f), nir_fneg(b, xx));
      zz = nir_fadd(b, zz, nir_fneg(b, yy));
      nir_intrinsic_instr *store =
         nir_store_global(b, zz, nir_imm_int64(b, 8));

      *progress = msl_nir_lower_algebraic_late(b->shader);
      nir_validate_shader(b->shader, NULL);
      /* Metal's backend must not split the sum again. */
      nir_alu_instr *sub = nir_def_as_alu(store->src[0].ssa);
      EXPECT_TRUE(nir_alu_instr_is_exact(sub));
      return eval(&sub->def, xx, x * x, yy, y * y);
   }
};

/* The two 16-bit UNORM values next to 0.5 decode to +-1/65535. */
#define TINY (1.0f / 65535.0f)

TEST_F(msl_lower_algebraic_late_test, unit_vector_z_is_not_negative)
{
   bool progress;
   EXPECT_EQ(z_squared(1.0f, TINY, nir_fp_fast_math, &progress), 0.0f);
   EXPECT_TRUE(progress);
}

TEST_F(msl_lower_algebraic_late_test, exact_order_is_kept)
{
   bool progress;
   EXPECT_LT(z_squared(1.0f, TINY, nir_fp_exact, &progress), 0.0f);
   EXPECT_FALSE(progress);
}
