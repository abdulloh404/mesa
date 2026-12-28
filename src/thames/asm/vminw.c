/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VMINW encoder.
// Same bit layout as VMAXW (c7x_encode_vmaxw) but different constants:
//   operand_low6 = 0x28 (vs VMAXW M: 0x2a, L/S: 0x38)
//   operand_mid6 constant = 6 (same as VMAXW L/S)
//   units: L1=0, L2=1, S1=2, S2=3
//
// Note: On L/S units, src2 uses the narrow bank encoding (VBL→0x8)
// while dst uses the wide one (VBL→0xC).

#include "vminw.h"
#include "c7x_encoder.h"

thames_encoded
asm_VMINW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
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
                              .operand_low6 = 0x28u,
                              .unit = unit_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
