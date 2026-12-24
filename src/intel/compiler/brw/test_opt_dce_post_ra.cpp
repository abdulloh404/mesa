/*
 * Copyright 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "test_helpers.h"
#include "brw_builder.h"

class dce_post_RA_test : public brw_shader_pass_test {};

TEST_F(dce_post_RA_test, mov_test1)
{
   brw_builder bld = make_shader(MESA_SHADER_FRAGMENT, 8);

   brw_reg g10 = brw_vec8_grf(10, 0);
   brw_reg g20 = brw_vec8_grf(20, 0);

   /* Group 0 and group 8 may have different channel enables. The copy to g20
    * may read channels that were not overwritten by the write of 456, so the
    * original write of 123 must not be eliminated.
    */
   bld.MOV(g10, brw_imm_ud(123))
      ->force_writemask_all = true;
   bld.MOV(g10, brw_imm_ud(456));
   bld.MOV(g20, g10)
      ->group = 8;
   bld.MOV(g20, g10);
   bld.MOV(g10, brw_imm_ud(789))
      ->force_writemask_all = true;

   EXPECT_NO_PROGRESS(brw_opt_dead_code_eliminate_post_RA, bld);
}

TEST_F(dce_post_RA_test, mov_test2)
{
   brw_builder bld = make_shader(MESA_SHADER_FRAGMENT, 8);

   brw_reg g10 = brw_vec8_grf(10, 0);
   brw_reg g20 = brw_vec8_grf(20, 0);

   /* Group 0 and group 8 may have different channel enables. The copy to g20
    * may read channels that were not overwritten by the write of 456, so the
    * original write of 123 must not be eliminated.
    */
   bld.MOV(g10, brw_imm_ud(123))
      ->group = 8;
   bld.MOV(g10, brw_imm_ud(456));
   bld.MOV(g20, g10)
      ->group = 8;
   bld.MOV(g20, g10);
   bld.MOV(g10, brw_imm_ud(789))
      ->force_writemask_all = true;

   EXPECT_NO_PROGRESS(brw_opt_dead_code_eliminate_post_RA, bld);
}
