/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "subrw.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── helpers ──────────────────────────────────────────────── */

static uint32_t
subrw_side_bit(uint32_t unit)
{
   return (unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S2X ||
           unit == THAMES_UNIT_M2)
             ? 1u
             : 0u;
}

static int
is_cross(uint32_t unit)
{
   return unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X;
}

static int
is_d_unit(uint32_t unit)
{
   return unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D2;
}

static int
is_m_unit(uint32_t unit)
{
   return unit == THAMES_UNIT_M1 || unit == THAMES_UNIT_M2;
}

/* ── immediate encoding ──────────────────────────────────── */

thames_encoded
asm_SUBRW(thames_unit unit, thames_reg src_r, int32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   int cross = is_cross(unit);

   /* D-unit uses the same 5-bit signed range as other units. */
   uint32_t cstx = (imm < -16 || imm > 15) ? 1u : 0u;
   uint32_t imm_lo = (uint32_t)imm & 0x1Fu;

   uint32_t src1_f = (src_num & 0xFu) << 1;

   /* src2_f bit1: bank flag (is_long, is_mid, is_D, or cross) */
   uint32_t src2_f;
   if (is_d_unit(unit))
      src2_f = ((imm_lo & 7u) << 2) | ((uint32_t)alu_is_d_bank(src_bank) << 1);
   else if (cross)
      src2_f = ((imm_lo & 7u) << 2) | 1u;
   else
      src2_f = ((imm_lo & 7u) << 2) | (((uint32_t)alu_is_long(src_bank) | (uint32_t)alu_is_mid(src_bank)) << 1);

   /* dst: imm[3] at bit0, imm[4] at bit1, CSTX flag at bit2, dst_num at [4:3]. */
   uint32_t dst_f;
   dst_f = ((imm_lo >> 3) & 1u) | (((imm_lo >> 4) & 1u) << 1) | (cstx << 2) | ((dst_num & 3u) << 3);

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t op_field, opcode;
   if (is_d_unit(unit)) {
      op_field = 0xDu;
      opcode = (unit == THAMES_UNIT_D2) ? 0x5Fu : 0x4Fu;
   } else if (is_m_unit(unit)) {
      op_field = 0x5u;
      opcode = 0x22u;
   } else {
      op_field = 0x5u;
      opcode = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X)
                  ? 0x61u
                  : 0x60u;
   }

   uint32_t word = c7x_encode_subrw((c7x_subrw_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = op_field,
      .opcode = opcode,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = subrw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
   if (cstx) {
      return thames_make_cstx(word, unit, ((uint32_t)imm >> 5u) & 0x7FFFFFFu);
   }
   return (thames_encoded){word, 0, 0};
}