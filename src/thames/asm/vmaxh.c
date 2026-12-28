/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Uses the same c7x_encode_vmaxw bit layout as VMINW/VMAXW but with
// operand_low6 = 0x34.  L/S units only (L1=0, L2=1, S1=2, S2=3).
//
// Operand order in disassembly: src1, src2, dst.
//
// Formula (same as VMINW but low6=0x34):
//   top4   = hi_wide(dst)
//   opcode = hi_narrow(src2) | ((dst.num & 3) << 4)
//   high6  = hi_narrow(src1) | ((src2.num & 3) << 4)
//   mid6   = 6 | ((src1.num & 3) << 4)
//   low6   = 0x34

#include "vmaxh.h"
#include "c7x_encoder.h"

thames_encoded
asm_VMAXH(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t unit_code;
   switch (unit) {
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

   uint32_t hi_dst = c7x_bank_hi_wide(dst);
   uint32_t hi_src2 = c7x_bank_hi_narrow(src2);
   uint32_t hi_src1 = c7x_bank_hi_narrow(src1);
   if (hi_dst == C7X_BANK_HI_INVALID || hi_src2 == C7X_BANK_HI_INVALID || hi_src1 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vmaxw((c7x_vmaxw_fields){
                              .unknown_top4 = hi_dst,
                              .opcode = hi_src2 | ((dst.num & 3u) << 4),
                              .operand_high6 = hi_src1 | ((src2.num & 3u) << 4),
                              .operand_mid6 = 6u | ((src1.num & 3u) << 4),
                              .operand_low6 = 0x34u,
                              .unit = unit_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
