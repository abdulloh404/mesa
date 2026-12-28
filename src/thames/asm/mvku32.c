/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// MVKU32 encoder.

#include "mvku32.h"
#include "c7x_encoder.h"

static uint32_t
mvku32_unit_code(thames_unit unit)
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
      return 0xffffffffu;
   }
}

thames_encoded
asm_MVKU32(thames_unit unit, uint32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t dst_num = dst_r.num;

   uint32_t unit_code = mvku32_unit_code(unit);
   if (unit_code == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t predicate = c7x_scalar_bank_hi_wide(dst_r);
   if (predicate == C7X_BANK_HI_INVALID) {
      return THAMES_ENCODING_FAIL();
   }
   uint32_t imm_u32 = imm & 0xFFFFFFFFu;
   uint32_t eff_imm;
   uint32_t opcode_extra;
   if (imm_u32 >= 0x400u) {
      eff_imm = imm_u32 & 0x1Fu;
      opcode_extra = 0x0Cu;
   } else {
      eff_imm = imm_u32 & 0xFFu;
      opcode_extra = (imm_u32 >> 8) & 0x3u;
   }

   uint32_t operand_field = 0x184u + (eff_imm << 10);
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
   if (imm_u32 >= 0x400u)
      return thames_make_cstx(word, unit, imm_u32 >> 5);
   return (thames_encoded){word, 0, 0};
}

thames_encoded
asm_MVKU32_P(thames_unit unit, uint32_t imm, thames_reg dst_r, thames_pred pred, uint32_t packet_continue)
{
   /* Predicate is handled via CCEXT header in packet_flush(),
    * not embedded in the instruction word.  Just delegate. */
   (void)pred;
   return asm_MVKU32(unit, imm, dst_r, packet_continue);
}