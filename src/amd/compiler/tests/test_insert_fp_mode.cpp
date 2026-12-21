/*
 * Copyright © 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */
#include "helpers.h"

using namespace aco;

/* The saturating fp8 conversion sets FP16_OVFL, which clamps f16 results that
 * overflow to MAX_FP16.
 */
static void
emit_cvt_pk_fp8_sat()
{
   bld.vop3(aco_opcode::p_v_cvt_pk_fp8_f32_ovfl, Definition(PhysReg(256), v2b),
            Operand(PhysReg(257), v1), Operand(PhysReg(258), v1));
}

BEGIN_TEST(insert_fp_mode.fp16_ovfl_cvt_pk_f16_f32)
   if (!setup_cs(NULL, GFX13))
      return;

   /* Rounding to nearest even can overflow to infinity, so FP16_OVFL must be cleared again. */
   //>> s_setreg_imm32_b32 0x1 imm:1473
   //! v2b: %0:v[0][0:16] = v_cvt_pk_fp8_f32 %0:v[1], %0:v[2]
   //! s_setreg_imm32_b32 0x0 imm:1473
   //! v1: %0:v[3] = v_cvt_pk_f16_f32 %0:v[1], %0:v[2]
   //! s_endpgm
   emit_cvt_pk_fp8_sat();
   bld.vop3(aco_opcode::v_cvt_pk_f16_f32, Definition(PhysReg(259), v1),
            Operand(PhysReg(257), v1), Operand(PhysReg(258), v1));

   finish_insert_fp_mode_test();
END_TEST

BEGIN_TEST(insert_fp_mode.fp16_ovfl_cvt_pkrtz_f16_f32)
   if (!setup_cs(NULL, GFX13))
      return;

   /* Rounding toward zero never overflows to infinity, so FP16_OVFL doesn't matter. */
   //>> s_setreg_imm32_b32 0x1 imm:1473
   //! v2b: %0:v[0][0:16] = v_cvt_pk_fp8_f32 %0:v[1], %0:v[2]
   //! v1: %0:v[3] = v_cvt_pkrtz_f16_f32_e64 %0:v[1], %0:v[2]
   //! s_endpgm
   emit_cvt_pk_fp8_sat();
   bld.vop3(aco_opcode::v_cvt_pkrtz_f16_f32_e64, Definition(PhysReg(259), v1),
            Operand(PhysReg(257), v1), Operand(PhysReg(258), v1));

   finish_insert_fp_mode_test();
END_TEST
