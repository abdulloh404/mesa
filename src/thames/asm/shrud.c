/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Immediate form: reuses c7x_encode_shruw() layout with bit 6 set (base 0x17C0).
// Register form: reuses c7x_encode_shrd() layout with opcode=0x30/0x31, op_field=0xB.

#include "shrud.h"
#include "asm_common.h"
#include "c7x_encoder.h"
#include "shift_common.h"

/* ── dst field for immediate form (same as SHRUW) ─────── */

static uint32_t
shrud_dst_field(uint32_t bank, uint32_t num)
{
   if (bank == BANK_AL || bank == BANK_BL)
      return 48u + num;
   if (bank == BANK_AM || bank == BANK_BM)
      return 32u + num;
   if (bank == BANK_D)
      return 16u + num;
   return num;
}

/* ── immediate form ──────────────────────────────────── */

thames_encoded
asm_SHRUD_I(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t unit_code = shift_unit_code(unit);
   if (unit_code == 0xffffffffu)
      return THAMES_ENCODING_FAIL();

   if (imm > 0x3Fu)
      return THAMES_ENCODING_FAIL();

   /* Bank validation (same rules as SHRUW) */
   if (unit == THAMES_UNIT_L1) {
      if (!((src_bank == BANK_A || src_bank == BANK_AL) &&
            (dst_bank == BANK_A || dst_bank == BANK_AL || dst_bank == BANK_AM || dst_bank == BANK_D)))
         return THAMES_ENCODING_FAIL();
   } else if (unit == THAMES_UNIT_L1X) {
      if (!(src_bank == BANK_B && (dst_bank == BANK_A || dst_bank == BANK_AL)))
         return THAMES_ENCODING_FAIL();
   } else if (unit == THAMES_UNIT_L2) {
      if (!((src_bank == BANK_B || src_bank == BANK_BL) &&
            (dst_bank == BANK_B || dst_bank == BANK_BL || dst_bank == BANK_BM)))
         return THAMES_ENCODING_FAIL();
   } else if (unit == THAMES_UNIT_L2X) {
      if (!(src_bank == BANK_A && (dst_bank == BANK_B || dst_bank == BANK_BL || dst_bank == BANK_BM)))
         return THAMES_ENCODING_FAIL();
   } else if (unit == THAMES_UNIT_S1) {
      if (!((src_bank == BANK_A || src_bank == BANK_AL) &&
            (dst_bank == BANK_A || dst_bank == BANK_AL || dst_bank == BANK_AM || dst_bank == BANK_D)))
         return THAMES_ENCODING_FAIL();
   } else if (unit == THAMES_UNIT_S2) {
      if (!((src_bank == BANK_B || src_bank == BANK_BL) &&
            (dst_bank == BANK_B || dst_bank == BANK_BL || dst_bank == BANK_BM)))
         return THAMES_ENCODING_FAIL();
   } else if (unit == THAMES_UNIT_S2X) {
      if (!(src_bank == BANK_A && dst_bank == BANK_BL))
         return THAMES_ENCODING_FAIL();
   }

   uint32_t src_long = (src_bank == BANK_AL || src_bank == BANK_BL) ? 1u : 0u;

   /* Encode using SHRUW layout but with bit 6 set.
    * c7x_encode_shruw base is 0x1780; we need 0x17C0.
    * Difference: 0x17C0 - 0x1780 = 0x40 = bit 6. */
   uint32_t word = c7x_encode_shruw((c7x_shruw_fields){
      .imm = imm,
      .src1 = shift_src_field(unit, src_num),
      .src_long = src_long,
      .dst = shrud_dst_field(dst_bank, dst_num),
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   word |= 0x40u; /* set bit 6: SHRUD vs SHRUW */

   return (thames_encoded){word, 0};
}

/* ── register form ───────────────────────────────────── */

thames_encoded
asm_SHRUD(thames_unit unit, thames_reg src_r, thames_reg shift_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t opcode, side;
   switch (unit) {
   case THAMES_UNIT_L1:
      opcode = 0x30u;
      side = 0u;
      break;
   case THAMES_UNIT_L1X:
      opcode = 0x30u;
      side = 0u;
      break;
   case THAMES_UNIT_L2:
      opcode = 0x30u;
      side = 1u;
      break;
   case THAMES_UNIT_L2X:
      opcode = 0x30u;
      side = 1u;
      break;
   case THAMES_UNIT_S1:
      opcode = 0x31u;
      side = 0u;
      break;
   case THAMES_UNIT_S2:
      opcode = 0x31u;
      side = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t src_num = src_r.num;
   uint32_t shift_num = shift_r.num;
   uint32_t dst_bank = dst_r.bank;
   uint32_t dst_num = dst_r.num;

   uint32_t is_long_src = alu_is_long(src_r.bank) ? 1u : 0u;
   uint32_t is_long_shift = alu_is_long(shift_r.bank) ? 1u : 0u;
   uint32_t is_cross = (unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X) ? 1u : 0u;

   uint32_t dst_f = ((dst_num & 3u) << 3) | (is_long_shift << 2);
   uint32_t src1_f = (src_num << 1);
   uint32_t src2_f = (shift_num << 2) | (is_long_src << 1) | is_cross;

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_shrd((c7x_shrd_fields){
                              .dst = dst_f,
                              .src1 = src1_f,
                              .src2 = src2_f,
                              .op_field = 0xBu,
                              .opcode = opcode,
                              .creg = (top4 >> 1) & 0x7u,
                              .z = top4 & 0x1u,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
