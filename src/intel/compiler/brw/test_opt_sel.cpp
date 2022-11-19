/*
 * Copyright 2025 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "test_helpers.h"
#include "brw_builder.h"

class select_test : public brw_shader_pass_test {};

TEST_F(select_test, nz_to_and)
{
   brw_builder bld = make_shader(MESA_SHADER_FRAGMENT, 16);
   brw_builder exp = make_shader(MESA_SHADER_FRAGMENT, 16);

   brw_reg dst0 = vgrf(bld, exp, BRW_TYPE_UD);
   brw_reg src0 = vgrf(bld, exp, BRW_TYPE_UD);
   brw_reg src1 = vgrf(bld, exp, BRW_TYPE_UD);

   bld.BOOL2FLAG(src0, BRW_CONDITIONAL_NZ);
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, src1, brw_imm_ud(0)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, src1, brw_imm_ud(0)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, brw_imm_ud(0), src1));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, brw_imm_ud(0), src1));

   EXPECT_PROGRESS(brw_opt_select, bld);

   exp.BOOL2FLAG(src0, BRW_CONDITIONAL_NZ);
   exp.AND(dst0, src0, src1);
   exp.AND(dst0, negate(src0), src1);
   exp.AND(dst0, negate(src0), src1);
   exp.AND(dst0, src0, src1);

   EXPECT_SHADERS_MATCH(bld, exp);
}

TEST_F(select_test, z_to_and)
{
   brw_builder bld = make_shader(MESA_SHADER_FRAGMENT, 16);
   brw_builder exp = make_shader(MESA_SHADER_FRAGMENT, 16);

   brw_reg dst0 = vgrf(bld, exp, BRW_TYPE_UD);
   brw_reg src0 = vgrf(bld, exp, BRW_TYPE_UD);
   brw_reg src1 = vgrf(bld, exp, BRW_TYPE_UD);

   bld.BOOL2FLAG(src0, BRW_CONDITIONAL_Z);
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, src1, brw_imm_ud(0)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, src1, brw_imm_ud(0)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, brw_imm_ud(0), src1));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, brw_imm_ud(0), src1));

   EXPECT_PROGRESS(brw_opt_select, bld);

   exp.BOOL2FLAG(src0, BRW_CONDITIONAL_Z);
   exp.AND(dst0, negate(src0), src1);
   exp.AND(dst0, src0, src1);
   exp.AND(dst0, src0, src1);
   exp.AND(dst0, negate(src0), src1);

   EXPECT_SHADERS_MATCH(bld, exp);
}

TEST_F(select_test, nz_to_or)
{
   brw_builder bld = make_shader(MESA_SHADER_FRAGMENT, 16);
   brw_builder exp = make_shader(MESA_SHADER_FRAGMENT, 16);

   brw_reg dst0 = vgrf(bld, exp, BRW_TYPE_UD);
   brw_reg src0 = vgrf(bld, exp, BRW_TYPE_UD);
   brw_reg src1 = vgrf(bld, exp, BRW_TYPE_UD);

   bld.BOOL2FLAG(src0, BRW_CONDITIONAL_NZ);
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, brw_imm_ud(~0), src1));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, brw_imm_ud(~0), src1));
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, src1, brw_imm_ud(~0)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, src1, brw_imm_ud(~0)));

   EXPECT_PROGRESS(brw_opt_select, bld);

   exp.BOOL2FLAG(src0, BRW_CONDITIONAL_NZ);
   exp.OR(dst0, src0, src1);
   exp.OR(dst0, negate(src0), src1);
   exp.OR(dst0, negate(src0), src1);
   exp.OR(dst0, src0, src1);

   EXPECT_SHADERS_MATCH(bld, exp);
}

TEST_F(select_test, z_to_or)
{
   brw_builder bld = make_shader(MESA_SHADER_FRAGMENT, 16);
   brw_builder exp = make_shader(MESA_SHADER_FRAGMENT, 16);

   brw_reg dst0 = vgrf(bld, exp, BRW_TYPE_UD);
   brw_reg src0 = vgrf(bld, exp, BRW_TYPE_UD);
   brw_reg src1 = vgrf(bld, exp, BRW_TYPE_UD);

   bld.BOOL2FLAG(src0, BRW_CONDITIONAL_Z);
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, brw_imm_ud(~0), src1));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, brw_imm_ud(~0), src1));
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, src1, brw_imm_ud(~0)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, src1, brw_imm_ud(~0)));

   EXPECT_PROGRESS(brw_opt_select, bld);

   exp.BOOL2FLAG(src0, BRW_CONDITIONAL_Z);
   exp.OR(dst0, negate(src0), src1);
   exp.OR(dst0, src0, src1);
   exp.OR(dst0, src0, src1);
   exp.OR(dst0, negate(src0), src1);

   EXPECT_SHADERS_MATCH(bld, exp);
}

TEST_F(select_test, nz_to_int_csel)
{
   set_gfx_verx10(110);

   brw_builder bld = make_shader(MESA_SHADER_FRAGMENT, 16);
   brw_builder exp = make_shader(MESA_SHADER_FRAGMENT, 16);

   brw_reg dst0 = vgrf(bld, exp, BRW_TYPE_D);
   brw_reg src0 = vgrf(bld, exp, BRW_TYPE_D);
   brw_reg src1 = vgrf(bld, exp, BRW_TYPE_D);
   brw_reg src2 = vgrf(bld, exp, BRW_TYPE_D);

   bld.BOOL2FLAG(src0, BRW_CONDITIONAL_NZ);
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, src1, src2));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, src1, src2));
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, brw_imm_d(1), src2));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, src1, brw_imm_d(1)));

   // These 0 cases would be AND if the other source did not have a modifier.
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, negate(src1), brw_imm_d(0)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, brw_imm_d(0), negate(src2)));

   // These ~0 cases would be OR if the other source did not have a modifier.
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, brw_imm_d(~0), negate(src2)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, negate(src1), brw_imm_d(~0)));

   EXPECT_PROGRESS(brw_opt_select, bld);

   exp.BOOL2FLAG(src0, BRW_CONDITIONAL_NZ);
   exp.CSEL(dst0, src1, src2, src0, BRW_CONDITIONAL_NZ);
   exp.CSEL(dst0, src2, src1, src0, BRW_CONDITIONAL_NZ);
   exp.CSEL(dst0, negate(src0), src2, src0, BRW_CONDITIONAL_NZ);
   exp.CSEL(dst0, negate(src0), src1, src0, BRW_CONDITIONAL_NZ);
   exp.CSEL(dst0, negate(src1), src0, src0, BRW_CONDITIONAL_NZ);
   exp.CSEL(dst0, negate(src2), src0, src0, BRW_CONDITIONAL_NZ);
   exp.CSEL(dst0, src0, negate(src2), src0, BRW_CONDITIONAL_NZ);
   exp.CSEL(dst0, src0, negate(src1), src0, BRW_CONDITIONAL_NZ);

   EXPECT_SHADERS_MATCH(bld, exp);
}

TEST_F(select_test, nz_to_int_add)
{
   set_gfx_verx10(90);

   brw_builder bld = make_shader(MESA_SHADER_FRAGMENT, 16);
   brw_builder exp = make_shader(MESA_SHADER_FRAGMENT, 16);

   brw_reg dst0 = vgrf(bld, exp, BRW_TYPE_D);
   brw_reg src0 = vgrf(bld, exp, BRW_TYPE_D);

   bld.BOOL2FLAG(src0, BRW_CONDITIONAL_NZ);
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, brw_imm_d(37), brw_imm_d(36)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, brw_imm_d(37), brw_imm_d(36)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, brw_imm_d(36), brw_imm_d(37)));
   set_predicate_inv(BRW_PREDICATE_NORMAL, true,
                     bld.SEL(dst0, brw_imm_d(36), brw_imm_d(37)));

   // On Gfx12 this could be integer MAD, and on Gfx12.5 it could be BFN.
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     bld.SEL(dst0, brw_imm_d(37), brw_imm_d(30)));

   EXPECT_PROGRESS(brw_opt_select, bld);

   exp.BOOL2FLAG(src0, BRW_CONDITIONAL_NZ);
   exp.ADD(dst0, negate(src0), brw_imm_ud(36));
   exp.ADD(dst0, src0, brw_imm_ud(37));
   exp.ADD(dst0, src0, brw_imm_ud(37));
   exp.ADD(dst0, negate(src0), brw_imm_ud(36));
   set_predicate_inv(BRW_PREDICATE_NORMAL, false,
                     exp.SEL(dst0, brw_imm_d(37), brw_imm_d(30)));

   EXPECT_SHADERS_MATCH(bld, exp);
}
