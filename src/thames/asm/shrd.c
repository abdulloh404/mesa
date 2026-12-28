/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Supports L1, L1X, L2, L2X, S1, S1X, S2, S2X units.

#include "shrd.h"
#include "asm_common.h"
#include "c7x_encoder.h"
#include "shift_common.h"

static int
shrd_is_cross(uint32_t unit)
{
   return unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X;
}

/* ── dst field for immediate form (same as SHLW) ─────── */

static uint32_t
shrd_i_dst_field(uint32_t bank, uint32_t num)
{
   if (bank == BANK_AL || bank == BANK_BL)
      return 48u + num;
   if (bank == BANK_BM || bank == BANK_AM)
      return 32u + num;
   if (bank == BANK_D)
      return 16u + num;
   return num;
}

/* ── immediate form ──────────────────────────────────── */

thames_encoded
asm_SHRD_I(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_num = src_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t unit_code = shift_unit_code(unit);
   if (unit_code == 0xffffffffu)
      return THAMES_ENCODING_FAIL();

   if (imm > 0x3Fu)
      return THAMES_ENCODING_FAIL();

   uint32_t src_long = (src_r.bank == BANK_AL || src_r.bank == BANK_BL) ? 1u : 0u;

   /* SHLW-family layout with base 0x12C0 (SHRD immediate variant).
    * imm[20:25], src1[14:18], src_long[19], dst[26:31], unit[1:2], pc[0] */
   uint32_t word = 0x12C0u;
   word |= (imm & 0x3Fu) << 20;
   word |= shift_src_field(unit, src_num) << 14;
   word |= src_long << 19;
   word |= shrd_i_dst_field(dst_bank, dst_num) << 26;
   word |= unit_code << 1;
   if (packet_continue)
      word |= 1u;

   return (thames_encoded){word, 0};
}

/* ── public entry point ──────────────────────────────────── */

thames_encoded
asm_SHRD(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t opcode, side;
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
      opcode = 0x70u;
      side = 0u;
      break;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      opcode = 0x70u;
      side = 1u;
      break;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
      opcode = 0x71u;
      side = 0u;
      break;
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      opcode = 0x71u;
      side = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   int cross = shrd_is_cross(unit);

   uint32_t src1_num = src1_r.num;
   uint32_t src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank;
   uint32_t dst_num = dst_r.num;

   uint32_t is_long_src1 = alu_is_long(src1_r.bank) ? 1u : 0u;
   uint32_t is_long_src2 = alu_is_long(src2_r.bank) ? 1u : 0u;

   uint32_t dst_f = ((dst_num & 3u) << 3) | (is_long_src2 << 2);
   uint32_t src1_f = (src1_num << 1);
   uint32_t src2_f = cross ? (1u | (src2_num << 2)) : ((src2_num << 2) | (is_long_src1 << 1));

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_shrd((c7x_shrd_fields){
                              .dst = dst_f,
                              .src1 = src1_f,
                              .src2 = src2_f,
                              .op_field = 0x9u,
                              .opcode = opcode,
                              .creg = (top4 >> 1) & 0x7u,
                              .z = top4 & 0x1u,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
