/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// STB encoder.

#include "stb.h"
#include "c7x_encoder.h"
#include "store_common.h"

thames_encoded
asm_STB(thames_unit unit, thames_reg src_r, thames_reg base_r, uint32_t offset, uint32_t postinc, uint32_t predicated,
        uint32_t pred_reg, uint32_t pred_neg, uint32_t packet_continue)
{
   uint32_t src_num = src_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   uint32_t unit_code = st_unit_code(unit);
   if (unit_code == 0xffffffffu)
      return THAMES_ENCODING_FAIL();

   if (!st_src_bank_allowed(unit, src_r.bank))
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

   uint32_t top4 = st_predicate_from_src(src_r.bank, src_num);

   uint32_t off_s = offset;
   uint32_t mid6_base = (off_s > 31u || is_PC) ? 5u : 1u;
   if (postinc)
      mid6_base |= 0x10u; /* bit 4 = post-increment flag */

   uint32_t low6 = 0x31u;
   uint8_t ccext_nib = 0;
   if (predicated) {
      if (pred_reg <= 1u && !(pred_reg == 1u && pred_neg)) {
         /* Instruction-level: A0/!A0/A1 (NOT !A1 — collides with unpredicated) */
         uint32_t pcode = ((pred_reg & 1u) << 1) | (pred_neg & 1u);
         low6 = (low6 & 0x0Fu) | (pcode << 4);
      } else {
         /* Can't encode instruction-level -> route to CCEXT0 */
         ccext_nib = (uint8_t)(2u * (pred_reg + 1u) + (pred_neg & 1u));
      }
   }

   uint32_t opcode = ((off_s >> 2) & 7u) | ((src_num & 3u) << 4);
   uint32_t high6 = (base_num >> 1) | ((base_bank == BANK_D) << 3) | ((off_s & 3u) << 4);
   uint32_t mid6 = mid6_base | ((base_num & 1u) << 5);

   uint32_t word = c7x_encode_stb((c7x_stb_fields){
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

/* Register-offset form: STB unit src, *base(D_reg) */
thames_encoded
asm_STB_DR(thames_unit unit, thames_reg src_r, thames_reg base_r, uint32_t index_D_num, uint32_t packet_continue)
{
   uint32_t src_num = src_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   uint32_t unit_code = st_unit_code(unit);
   if (unit_code == 0xffffffffu)
      return THAMES_ENCODING_FAIL();

   if (!st_src_bank_allowed(unit, src_r.bank))
      return THAMES_ENCODING_FAIL();

   uint32_t top4 = st_predicate_from_src(src_r.bank, src_num);
   uint32_t opcode = ((src_num & 3u) << 4) | 4u;
   uint32_t high6 = (base_num >> 1) | ((base_bank == BANK_D) << 3) | ((index_D_num & 0xFu) << 4);
   uint32_t mid6 = 9u | ((base_num & 1u) << 5);

   return (thames_encoded){c7x_encode_stb((c7x_stb_fields){
                              .unknown_top4 = top4,
                              .opcode = opcode,
                              .operand_low6 = 0x31u,
                              .operand_mid6 = mid6,
                              .operand_high6 = high6,
                              .unit = unit_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0, 0, 0};
}
