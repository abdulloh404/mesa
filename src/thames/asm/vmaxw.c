/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VMAXW encoder.
//
// M-unit formulas (VMAXW .M1/.M2 src1,src2,dst):
//   unknown_top4  = hi_wide(dst)
//   opcode        = hi_wide(src2)   | ((dst.num & 3) << 4)
//   operand_high6 = hi_narrow(src1) | ((src2.num & 3) << 4)
//   operand_mid6  = 3 | ((src1.num & 3) << 4)
//   operand_low6  = 0x2a
//   unit          = M1: 4, M2: 5
//
// L/S-unit formulas (VMAXW .L1/.L2/.S1/.S2 src1,src2,dst):
//   unknown_top4  = hi_wide(dst)                             ← same as M
//   opcode        = hi_narrow(src2) | ((dst.num & 3) << 4)   ← narrow, not wide
//   operand_high6 = hi_narrow(src1) | ((src2.num & 3) << 4)  ← same as M
//   operand_mid6  = 6 | ((src1.num & 3) << 4)                ← 6 not 3
//   operand_low6  = 0x38                                     ← 0x38 not 0x2a
//   unit          = L1: 0, L2: 1, S1: 2, S2: 3

#include "vmaxw.h"
#include "c7x_encoder.h"

thames_encoded
asm_VMAXW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t unit_code;
   uint32_t lo6, mid6_base;
   uint32_t opc_src2_hi;

   switch (unit) {
   case THAMES_UNIT_M1:
      unit_code = 0x4u;
      break;
   case THAMES_UNIT_M2:
      unit_code = 0x5u;
      break;
   case THAMES_UNIT_L1:
      unit_code = 0x0u;
      break;
   case THAMES_UNIT_L2:
      unit_code = 0x1u;
      break;
   case THAMES_UNIT_S1:
      unit_code = 0x2u;
      break;
   case THAMES_UNIT_S2:
      unit_code = 0x3u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   if (unit == THAMES_UNIT_M1 || unit == THAMES_UNIT_M2) {
      lo6 = 0x2Au;
      mid6_base = 3u;
      opc_src2_hi = c7x_bank_hi_wide(src2); /* M: VBL→0xC */
   } else {
      lo6 = 0x38u;
      mid6_base = 6u;
      opc_src2_hi = c7x_bank_hi_narrow(src2); /* L/S: VBL→0x8 */
   }

   uint32_t hi_dst = c7x_bank_hi_wide(dst);
   uint32_t hi_src1 = c7x_bank_hi_narrow(src1);
   if (hi_dst == C7X_BANK_HI_INVALID || hi_src1 == C7X_BANK_HI_INVALID || opc_src2_hi == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vmaxw((c7x_vmaxw_fields){
                              .unknown_top4 = hi_dst,
                              .opcode = opc_src2_hi | ((dst.num & 3u) << 4),
                              .operand_high6 = hi_src1 | ((src2.num & 3u) << 4),
                              .operand_mid6 = mid6_base | ((src1.num & 3u) << 4),
                              .operand_low6 = lo6,
                              .unit = unit_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
