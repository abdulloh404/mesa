/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// SHRW encoder.

#include "shrw.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── helpers ──────────────────────────────────────────────── */

static uint32_t
shrw_side_bit(uint32_t unit)
{
   return (unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S2) ? 1u : 0u;
}

static uint32_t
shrw_is_long(uint32_t bank)
{
   return (bank == BANK_AL || bank == BANK_BL) ? 1u : 0u;
}

/* ── IMM path ────────────────────────────────────────────── */

static uint32_t
shrw_imm(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t dst_bank, uint32_t dst_num, uint32_t imm5,
         uint32_t packet_continue)
{
   /* dst_f encodes the destination register + the upper imm bits */
   uint32_t dst_f = ((dst_num & 3u) << 3) | (imm5 >> 3);
   /* src1_f encodes the value being shifted */
   uint32_t src1_f = (src1_num << 1);
   /* src2_f encodes lower imm bits + long flag + cross flag */
   uint32_t is_cross = (unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X) ? 1u : 0u;
   uint32_t src2_f = ((imm5 & 7u) << 2) | (shrw_is_long(src1_bank) << 1) | is_cross;

   uint32_t opcode = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2) ? 0x21u : 0x20u;
   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_shrw_rr((c7x_shrw_rr_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x9u,
      .opcode = opcode,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = shrw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── REG path ────────────────────────────────────────────── */

static uint32_t
shrw_reg(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t shift_bank, uint32_t shift_num,
         uint32_t dst_bank, uint32_t dst_num, uint32_t packet_continue)
{
   /* Standard ALU pattern */
   uint32_t is_cross = (unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X) ? 1u : 0u;
   uint32_t dst_f = ((dst_num & 3u) << 3) | (shrw_is_long(shift_bank) << 2);
   uint32_t src1_f = (src1_num << 1);
   uint32_t src2_f = (shift_num << 2) | (shrw_is_long(src1_bank) << 1) | is_cross;

   uint32_t opcode = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2) ? 0x61u : 0x60u;

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_shrw_rr((c7x_shrw_rr_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x9u,
      .opcode = opcode,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = shrw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── public entry point ──────────────────────────────────── */

thames_encoded
asm_SHRW(thames_unit unit, thames_reg src1_r, thames_src src2, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   if (src2.is_imm) {
      uint32_t imm5 = (uint32_t)src2.imm & 0x1Fu;

      if (!(unit == THAMES_UNIT_L1 || unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_L2X ||
            unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2))
         return THAMES_ENCODING_FAIL();

      return (thames_encoded){shrw_imm(unit, src1_bank, src1_num, dst_bank, dst_num, imm5, packet_continue), 0};
   }

   /* register path */
   if (!(unit == THAMES_UNIT_L1 || unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_L2X ||
         unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2))
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){
      shrw_reg(unit, src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num, packet_continue), 0};
}
