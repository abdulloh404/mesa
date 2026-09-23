/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// EXTUV encoder.

#include "extuv.h"
#include "c7x_encoder.h"

static uint32_t
extuv_unit_code(uint32_t unit)
{
   switch (unit) {
   case THAMES_UNIT_L2:
      return 1u;
   case THAMES_UNIT_S2:
      return 3u;
   default:
      return 0xffffffffu;
   }
}

thames_encoded
asm_EXTUV(thames_unit unit, thames_reg src, uint32_t imm1, uint32_t imm2, uint32_t imm3, thames_reg dst_r,
          uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t unit_code = extuv_unit_code(unit);
   if (unit_code == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }

   if (src.bank != BANK_VB || src.num > 15u) {
      return THAMES_ENCODING_FAIL();
   }

   if (dst_bank != BANK_B && dst_bank != BANK_BL && dst_bank != BANK_BM) {
      return THAMES_ENCODING_FAIL();
   }

   if (imm1 > 0xfu) {
      return THAMES_ENCODING_FAIL();
   }

   if (imm2 > 0x38u || (imm2 % 8u) != 0u) {
      return THAMES_ENCODING_FAIL();
   }

   if (imm3 > 0x38u || (imm3 % 8u) != 0u) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t top4 = c7x_bank_hi_wide(dst_r);
   if (top4 == C7X_BANK_HI_INVALID) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t opcode = 0x08u + ((dst_num % 4u) << 4);
   uint32_t low6 = 0x0Au;
   uint32_t mid6 = ((src.num % 4u) << 4) | 0x03u;
   uint32_t high6 = (imm1 << 4) | (src.num / 4u);

   uint32_t word = c7x_encode_extuv((c7x_extuv_fields){
      .unknown_top4 = top4,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   uint32_t cstx_val = (imm3 << 8) | imm2;
   return thames_make_cstx(word, unit, cstx_val);
}
