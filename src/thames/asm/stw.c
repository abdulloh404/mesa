/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// STW encoder.

#include "stw.h"
#include "c7x_encoder.h"
#include "store_common.h"

thames_encoded
asm_STW(thames_unit unit, thames_reg src_r, thames_reg base_r, uint32_t offset, uint32_t predicated, uint32_t pred_reg,
        uint32_t pred_neg, uint32_t packet_continue)
{
   uint32_t src_num = src_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   uint32_t unit_code = st_unit_code(unit);
   if (unit_code == 0xffffffffu)
      return THAMES_ENCODING_FAIL();

   if (!st_src_bank_allowed(unit, src_r.bank))
      return THAMES_ENCODING_FAIL();

   /* top4 carries src_num>>2 in two bits below the B/D bank flags; a
    * src_num above 15 sets bit 2, colliding with the B-bank flag. */
   if (src_num > 15u)
      return THAMES_ENCODING_FAIL();

   /* Accept A, D, and PC banks for base register.
    * PC-relative is encoded as A15 + large-offset path. */
   uint32_t is_PC = (base_bank == BANK_PC);
   if (is_PC) {
      base_bank = BANK_A;
      base_num = 15u;
   }

   if (base_bank != BANK_A && base_bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   /* high6 is base_num>>1 with the D-bank flag at bit 3; base_num above 15
    * overruns into that flag. */
   if (base_num > 15u)
      return THAMES_ENCODING_FAIL();

   uint32_t top4 = st_predicate_from_src(src_r.bank, src_num);

   /* Offset scaled by element size (4 bytes for STW) */
   uint32_t off_s = offset >> 2;

   uint32_t low6 = 0x35u;
   uint8_t ccext_nib = 0;
   if (predicated) {
      if (pred_reg <= 1u && !(pred_reg == 1u && pred_neg)) {
         /* Instruction-level: A0/!A0/A1 (NOT !A1 — collides with unpredicated) */
         uint32_t pcode = ((pred_reg & 1u) << 1) | (pred_neg ? 1u : 0u);
         low6 = (low6 & 0x0Fu) | (pcode << 4);
      } else {
         /* Can't encode instruction-level -> route to CCEXT0 */
         ccext_nib = (uint8_t)(2u * (pred_reg + 1u) + (pred_neg & 1u));
      }
   }

   uint32_t opcode, high6, mid6;

   if (off_s <= 31u && !is_PC) {
      /* Small offset (0–124): 5-bit off_s across high6 and opcode */
      mid6 = 1u | ((base_num & 1u) << 5);
      high6 = (base_num >> 1) | ((base_bank == BANK_D) << 3) | ((off_s & 3u) << 4);
      opcode = (off_s >> 2) | ((src_num & 3u) << 4);
   } else {
      /* Large offset (128+): 3-bit off_s in opcode only */
      mid6 = 5u | ((base_num & 1u) << 5);
      high6 = (base_num >> 1) | ((base_bank == BANK_D) << 3);
      opcode = (off_s & 7u) | ((src_num & 3u) << 4);
   }

   uint32_t word = c7x_encode_stw((c7x_stw_fields){
      .unknown_top4 = top4,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   thames_encoded result;
   if (off_s > 31u || is_PC)
      result = thames_make_cstx(word, unit, offset >> 5);
   else
      result = (thames_encoded){word, 0, 0, 0};
   result.ccext_pred = ccext_nib;
   return result;
}
