/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

//
// STKW stores a small immediate to memory at base+offset.
// The immediate value is carried entirely in the preceding CSTX word,
// not in the STKW instruction itself.
//
// Base register encoding uses a combined register number:
//   combined = (D-bank ? num+16 : num)
//   mid6[5]     = combined[0]
//   high6[3:0]  = combined[4:1]
//
// Two offset modes:
//   Mode A (offset < 0x80): 5-bit scaled offset encoded natively
//     opcode[2:0] = sc[4:2],  high6[5:4] = sc[1:0]
//   Mode B (offset >= 0x80): 3-bit scaled offset, upper bits in CSTX
//     opcode[2:0] = sc[2:0]

#include "stkw.h"
#include "c7x_encoder.h"

thames_encoded
asm_STKW(thames_unit unit, uint32_t imm, thames_reg base_r, uint32_t offset, uint32_t predicated, uint32_t pred_reg,
         uint32_t pred_neg, uint32_t packet_continue)
{
   /* D1 → unit=0, D2 → unit=1 */
   uint32_t unit_field = (unit == THAMES_UNIT_D2 || unit == THAMES_UNIT_D2X) ? 1u : 0u;
   if (unit_field == 0u && unit != THAMES_UNIT_D1 && unit != THAMES_UNIT_D1X)
      return THAMES_ENCODING_FAIL();

   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   /* Combined register number: D-bank regs offset by 16 */
   uint32_t comb = (base_bank == BANK_D) ? base_num + 16u : base_num;

   uint32_t sc = offset >> 2; /* word-scaled offset */

   /* Predicate encoding in low6 bits [5:4]:
    *   bit5 = pred register (0=A0, 1=A1)
    *   bit4 = negated (0=true sense, 1=inverted)
    *   Unpredicated = 0x35 (same as [!A1]) */
   uint32_t low6;
   uint8_t ccext_nib = 0;
   if (predicated) {
      if (pred_reg <= 1u && !(pred_reg == 1u && pred_neg)) {
         /* Inline: A0/!A0/A1 (NOT !A1 — collides with unpredicated) */
         low6 = 0x05u | (pred_reg << 5) | (pred_neg << 4);
      } else {
         /* Wide predicate: defer to CCEXT */
         low6 = 0x35u;
         ccext_nib = (uint8_t)(2u * (pred_reg + 1u) + (pred_neg & 1u));
      }
   } else {
      low6 = 0x35u;
   }

   uint32_t opcode, mid6, high6;

   if (offset < 0x80u) {
      /* Mode A: native 5-bit offset encoding */
      opcode = 0x30u | ((sc >> 2) & 0x7u);
      mid6 = 0x01u | ((comb & 1u) << 5);
      high6 = (comb >> 1) | ((sc & 0x3u) << 4);
   } else {
      /* Mode B: extended offset (upper bits in CSTX) */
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
      .unit = unit_field,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   /* STKW uses opposite CSTX slots compared to normal D-unit instructions:
    *   D1 (unit_field=0): imm in CSTX0, Mode-B offset in CSTX1
    *   D2 (unit_field=1): imm in CSTX1, Mode-B offset in CSTX0
    */
   uint32_t c0, c1;
   if (unit_field == 0u) {
      c0 = THAMES_CSTX_PRESENT | (imm & 0x7FFFFFFu);
      c1 = (offset >= 0x80u) ? (THAMES_CSTX_PRESENT | ((offset >> 5) & 0x7FFFFFFu)) : 0u;
   } else {
      c1 = THAMES_CSTX_PRESENT | (imm & 0x7FFFFFFu);
      c0 = (offset >= 0x80u) ? (THAMES_CSTX_PRESENT | ((offset >> 5) & 0x7FFFFFFu)) : 0u;
   }
   thames_encoded result = {word, c0, c1};
   result.ccext_pred = ccext_nib;
   return result;
}
