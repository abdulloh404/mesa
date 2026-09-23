/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Identical field layout to STKW but with operand_low6 = 0x37 for
// unpredicated D1 (STKW uses 0x35).
//
// Example: STKD .D1 0x1,*A8(0) = 0xfc040770
//   operand_low6 = 0x37 (vs STKW 0x35, bit1 also set)
// Only the .D1 form is encoded.

#include "stkd.h"
#include "c7x_encoder.h"

thames_encoded
asm_STKD(thames_unit unit, uint32_t imm, thames_reg base_r, uint32_t offset, uint32_t predicated, uint32_t pred_reg,
         uint32_t pred_neg, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_D1 && unit != THAMES_UNIT_D1X)
      return THAMES_ENCODING_FAIL();

   uint32_t base_bank = base_r.bank, base_num = base_r.num;
   uint32_t comb = (base_bank == BANK_D) ? base_num + 16u : base_num;
   uint32_t sc = offset >> 2;

   /* STKD uses 0x37 as the unpredicated sentinel (vs STKW's 0x35) */
   uint32_t low6;
   uint8_t ccext_nib = 0;
   if (predicated) {
      if (pred_reg <= 1u && !(pred_reg == 1u && pred_neg)) {
         low6 = 0x07u | (pred_reg << 5) | (pred_neg << 4);
      } else {
         low6 = 0x37u;
         ccext_nib = (uint8_t)(2u * (pred_reg + 1u) + (pred_neg & 1u));
      }
   } else {
      low6 = 0x37u;
   }

   uint32_t opcode, mid6, high6;
   if (offset < 0x80u) {
      opcode = 0x30u | ((sc >> 2) & 0x7u);
      mid6 = 0x01u | ((comb & 1u) << 5);
      high6 = (comb >> 1) | ((sc & 0x3u) << 4);
   } else {
      opcode = 0x30u | (sc & 0x7u);
      mid6 = 0x05u | ((comb & 1u) << 5);
      high6 = comb >> 1;
   }

   uint32_t word = c7x_encode_stkw((c7x_stkw_fields){
      .unknown_top4 = 0xFu,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   /* STKD always uses CSTX0 for the immediate value. */
   uint32_t c0 = THAMES_CSTX_PRESENT | (imm & 0x7FFFFFFu);
   uint32_t c1 = 0u;
   if (offset >= 0x80u)
      c1 = THAMES_CSTX_PRESENT | ((offset >> 5) & 0x7FFFFFFu);
   thames_encoded result = {word, c0, c1};
   result.ccext_pred = ccext_nib;
   return result;
}
