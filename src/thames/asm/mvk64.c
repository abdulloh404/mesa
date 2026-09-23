/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Reuses c7x_encode_mvku32() layout with operand base 0x18C.
// Always uses both CSTX0 and CSTX1 slots.
//
// 64-bit immediate split:
//   imm[7:0]   → operand_field via eff_imm
//   imm[9:8]   → opcode_extra = 0x08 + ((imm>>8)&3)
//   imm[36:10] → CSTX0 (27 bits)
//   imm[63:37] → CSTX1 (27 bits)

#include "mvk64.h"
#include "c7x_encoder.h"

static uint32_t
mvk64_unit_code(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
      return 0u;
   case THAMES_UNIT_L2:
      return 1u;
   case THAMES_UNIT_S1:
      return 2u;
   case THAMES_UNIT_S2:
      return 3u;
   default:
      return 0xFFFFFFFFu;
   }
}

thames_encoded
asm_MVK64(thames_unit unit, uint64_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t unit_code = mvk64_unit_code(unit);
   if (unit_code == 0xFFFFFFFFu)
      return THAMES_ENCODING_FAIL();

   uint32_t dst_num = dst_r.num;
   uint32_t predicate = c7x_scalar_bank_hi_wide(dst_r);
   if (predicate == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t eff_imm = (uint32_t)(imm & 0xFFu);
   uint32_t opcode_extra = 0x08u + (uint32_t)((imm >> 8) & 0x3u);

   uint32_t operand_field = 0x18Cu + (eff_imm << 10);
   uint32_t low6 = operand_field & 0x3Fu;
   uint32_t mid6 = (operand_field >> 6) & 0x3Fu;
   uint32_t high6 = (operand_field >> 12) & 0x3Fu;

   uint32_t opcode = ((dst_num & 0x3u) << 4) | opcode_extra;

   uint32_t word = c7x_encode_mvku32((c7x_mvku32_fields){
      .unknown_top4 = predicate,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });

   uint32_t cstx0_val = (uint32_t)((imm >> 10) & 0x07FFFFFFu);
   uint32_t cstx1_val = (uint32_t)((imm >> 37) & 0x07FFFFFFu);

   return (thames_encoded){
      word,
      THAMES_CSTX_PRESENT | cstx0_val,
      THAMES_CSTX_PRESENT | cstx1_val,
   };
}
