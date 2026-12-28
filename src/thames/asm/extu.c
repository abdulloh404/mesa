/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Encoder for EXTU (unsigned bit-field extract).
// Same bit layout as EXT but with opcode base 0x00001dc0 and .imm = imm1 (no
// sign bit forced).

#include "extu.h"
#include "c7x_encoder.h"

static uint32_t
extu_unit_code(uint32_t unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
      return 0u;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      return 1u;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
      return 2u;
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      return 3u;
   default:
      return 0xffffffffu;
   }
}

static uint32_t
extu_src_field(uint32_t unit, uint32_t bank, uint32_t num)
{
   if ((unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_S1X) && bank == BANK_B) {
      return 16u + num;
   }
   if ((unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S2X) && bank == BANK_A) {
      return 16u + num;
   }
   if (bank == BANK_AL || bank == BANK_BL) {
      return 32u + num;
   }
   if (bank == BANK_A || bank == BANK_B) {
      return num;
   }
   return 0xffffffffu;
}

static uint32_t
extu_dst_field(uint32_t bank, uint32_t num)
{
   if (bank == BANK_AL || bank == BANK_BL) {
      return 48u + num;
   }
   if (bank == BANK_AM || bank == BANK_BM) {
      return 32u + num;
   }
   if (bank == BANK_D) {
      return 16u + num;
   }
   if (bank == BANK_A || bank == BANK_B) {
      return num;
   }
   return 0xffffffffu;
}

thames_encoded
asm_EXTU(thames_unit unit, thames_reg src_r, uint32_t imm1, uint32_t imm2, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t unit_code = extu_unit_code(unit);
   if (unit_code == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }
   if (imm1 > 0x3Fu || imm2 > 0x3Fu) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t src_field = extu_src_field(unit, src_bank, src_num);
   uint32_t dst_field = extu_dst_field(dst_bank, dst_num);
   if (src_field == 0xffffffffu || dst_field == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }

   // Same bit layout as EXT but base = 0x00001dc0 and .imm = imm1 (unsigned,
   // no sign-bit forced).
   uint32_t word = c7x_encode_extu((c7x_extu_fields){
      .dst_field = dst_field,
      .imm1 = imm1,
      .src_field = src_field,
      .unit_code = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   uint32_t cstx_val = (imm2 << 1) | (imm1 >> 5);
   return thames_make_cstx(word, unit, cstx_val);
}
