/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "subw.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── helpers ──────────────────────────────────────────────── */

static uint32_t
subw_side_bit(uint32_t unit)
{
   switch (unit) {
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
   case THAMES_UNIT_M2:
      return 1u;
   default:
      return 0u;
   }
}

static int
is_cross(uint32_t unit)
{
   return unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_S2X || unit == THAMES_UNIT_S1X;
}

/* ── L/S register-register encoding ──────────────────────── */

static uint32_t
subw_ls_reg(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num,
            uint32_t dst_bank, uint32_t dst_num, uint32_t packet_continue)
{
   int cross = is_cross(unit);
   int src2_ext = alu_is_long(src2_bank) || alu_is_mid(src2_bank);
   int is_s = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S2X);

   uint32_t src1_f = (src1_num & 0xFu) << 1;
   uint32_t src2_f =
      cross ? (1u | ((src2_num & 7u) << 2)) : ((uint32_t)alu_is_long(src1_bank) << 1) | ((src2_num & 7u) << 2);
   uint32_t dst_f = ((src2_num >> 3) & 1u) | ((uint32_t)src2_ext << 2) | ((dst_num & 3u) << 3);

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_subw((c7x_subw_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x5u,
      .opcode = is_s ? 0x21u : 0x20u,
      .creg = (top4 >> 1) & 7u,
      .z = top4 & 1u,
      .side = subw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── D-unit register-register encoding ───────────────────── */

static uint32_t
subw_d_reg(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num,
           uint32_t dst_bank, uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t src1_f = (src1_num & 0xFu) << 1;
   uint32_t d_flag_src2 = (uint32_t)alu_is_d_bank(src1_bank);
   uint32_t d_flag_dst = (uint32_t)alu_is_d_bank(src2_bank);

   uint32_t src2_f = (d_flag_src2 << 1) | ((src2_num & 7u) << 2);
   uint32_t dst_f = ((src2_num >> 3) & 1u) | (d_flag_dst << 2) | ((dst_num & 3u) << 3);

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_subw((c7x_subw_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0xCu,
      .opcode = 0x0Fu,
      .creg = (top4 >> 1) & 7u,
      .z = top4 & 1u,
      .side = subw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── M-unit register-register encoding ───────────────────── */

static uint32_t
subw_m_reg(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num,
           uint32_t dst_bank, uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t dst_f = (dst_num & 0xFu) | (((uint32_t)(alu_is_long(dst_bank) || alu_is_d_bank(dst_bank))) << 4);
   uint32_t src1_f = 1u;
   uint32_t src2_f = src2_num & 0x1Fu;

   uint32_t b31 = 0, b25 = 0, b19 = 0, b18 = 0;
   uint32_t b14_17 = src1_num & 0xFu;

   if (unit == THAMES_UNIT_M1X) {
      b18 = 1u;
      b25 = (uint32_t)alu_is_mid(src2_bank);
      b31 = (uint32_t)(alu_is_mid(dst_bank) || alu_is_long(dst_bank));
   } else { /* M1 / M2 */
      b31 = (uint32_t)(alu_is_long(dst_bank) || alu_is_mid(dst_bank));
      b25 = (uint32_t)alu_is_mid(src2_bank);
      b19 = (uint32_t)(alu_is_mid(src1_bank) || alu_is_long(src1_bank));
   }

   return c7x_encode_subw_m((c7x_subw_m_fields){
      .dst = dst_f,
      .src2 = src2_f,
      .src1 = src1_f,
      .op_bit31 = b31,
      .op_bit25 = b25,
      .op_bit19 = b19,
      .op_bit18 = b18,
      .op_bits14_17 = b14_17,
      .op_bits7_8 = 1u,
      .op_bit3 = 1u,
      .side = subw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── public entry point ──────────────────────────────────── */

thames_encoded
asm_SUBW(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t src2_bank = src2_r.bank, src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   if (unit == THAMES_UNIT_M1 || unit == THAMES_UNIT_M1X || unit == THAMES_UNIT_M2)
      return (thames_encoded){
         subw_m_reg(unit, src1_bank, src1_num, src2_bank, src2_num, dst_bank, dst_num, packet_continue), 0};

   if (unit == THAMES_UNIT_D1)
      return (thames_encoded){
         subw_d_reg(unit, src1_bank, src1_num, src2_bank, src2_num, dst_bank, dst_num, packet_continue), 0};

   return (thames_encoded){
      subw_ls_reg(unit, src1_bank, src1_num, src2_bank, src2_num, dst_bank, dst_num, packet_continue), 0};
}
