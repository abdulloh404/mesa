/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "addw.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── helpers ──────────────────────────────────────────────── */

static uint32_t
addw_side_bit(uint32_t unit)
{
   switch (unit) {
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
   case THAMES_UNIT_C2:
   case THAMES_UNIT_C2X:
      return 1u;
   default:
      return 0u;
   }
}

static int
is_cross(uint32_t unit)
{
   return unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_M1X || unit == THAMES_UNIT_M2X ||
          unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X;
}

static int
is_m_unit(uint32_t unit)
{
   return unit == THAMES_UNIT_M1 || unit == THAMES_UNIT_M1X || unit == THAMES_UNIT_M2 || unit == THAMES_UNIT_M2X;
}

/* Bits 31..26 of an M-unit destination: a two-bit bank code (base 0, D 1,
 * mid 2, long 3) above the four-bit register number.  The wide nibble is
 * exactly that code above the top two bits of the number, and it already
 * refuses a vector bank and a number past fifteen — which the M encoders
 * used to truncate into a different register of the same file. */
static uint32_t
addw_m_dst_field(uint32_t dst_bank, uint32_t dst_num)
{
   uint32_t hi = c7x_scalar_bank_hi_wide((thames_reg){dst_bank, dst_num});
   if (hi == C7X_BANK_HI_INVALID)
      return C7X_BANK_HI_INVALID;
   return (hi << 2) | (dst_num & 3u);
}

/* An M-unit source names the unit's own file or the mid file beside it, with
 * four bits of register number; a cross source reaches the plain file only. */
static int
addw_m_src_ok(uint32_t bank, uint32_t num, int allow_mid)
{
   if (num > 15u)
      return 0;
   if (alu_is_mid(bank))
      return allow_mid;
   return bank == BANK_A || bank == BANK_B;
}

/* ── L/S register-register encoding ──────────────────────── */

static uint32_t
addw_ls_reg(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num,
            uint32_t dst_bank, uint32_t dst_num, uint32_t packet_continue)
{
   int cross = is_cross(unit);
   int src2_ext = alu_is_long(src2_bank) || alu_is_mid(src2_bank);
   int is_s = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X);

   uint32_t src1_f = (src1_num & 0xFu) << 1;
   uint32_t src2_f =
      cross ? (1u | ((src2_num & 7u) << 2)) : ((uint32_t)alu_is_long(src1_bank) << 1) | ((src2_num & 7u) << 2);
   uint32_t dst_f = ((src2_num >> 3) & 1u) | ((uint32_t)src2_ext << 2) | ((dst_num & 3u) << 3);

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addw((c7x_addw_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0u,
      .opcode = is_s ? 0x61u : 0x60u,
      .creg = (top4 >> 1) & 7u,
      .z = top4 & 1u,
      .side = addw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── D-unit register-register encoding ───────────────────── */

static uint32_t
addw_d_reg(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num,
           uint32_t dst_bank, uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t src1_f = (src1_num & 0xFu) << 1;
   uint32_t d_flag_src2 = (uint32_t)alu_is_d_bank(src1_bank);

   /* D-bank flag for the dst field bit 2: always from the src2 bank */
   uint32_t d_flag_dst = (uint32_t)alu_is_d_bank(src2_bank);

   uint32_t src2_f = (d_flag_src2 << 1) | ((src2_num & 7u) << 2);
   uint32_t dst_f = ((src2_num >> 3) & 1u) | (d_flag_dst << 2) | ((dst_num & 3u) << 3);

   uint32_t opcode = (unit == THAMES_UNIT_D1) ? 0x0Fu : 0x1Fu;
   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addw((c7x_addw_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 4u,
      .opcode = opcode,
      .creg = (top4 >> 1) & 7u,
      .z = top4 & 1u,
      .side = addw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── M-unit per-unit extra-field helpers ──────────────────── */

static void
addw_m_extra(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, int is_imm, uint32_t *bit25,
             uint32_t *bit19, uint32_t *bit18, uint32_t *bits14_17)
{
   *bit25 = 0;
   *bit19 = 0;
   *bit18 = 0;
   *bits14_17 = src1_num & 0xFu;

   switch (unit) {
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M2:
      *bit19 = (uint32_t)alu_is_mid(src1_bank);
      *bit25 = !is_imm ? (uint32_t)alu_is_mid(src2_bank) : 0u;
      break;
   case THAMES_UNIT_M1X:
   case THAMES_UNIT_M2X:
      *bit18 = 1u;
      *bit25 = !is_imm ? (uint32_t)alu_is_mid(src2_bank) : 0u;
      break;
   }
}

/* ── M-unit register-register encoding ───────────────────── */

static uint32_t
addw_m_reg(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num,
           uint32_t dst_bank, uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t dst6 = addw_m_dst_field(dst_bank, dst_num);
   if (dst6 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();
   if (!addw_m_src_ok(src1_bank, src1_num, !is_cross(unit)) || !addw_m_src_ok(src2_bank, src2_num, 1))
      return THAMES_ENCODING_FAIL_WORD();

   uint32_t dst_f = dst6 & 0x1Fu;
   uint32_t src1_f = 0u;
   uint32_t src2_f = src2_num & 0x1Fu;

   uint32_t b31 = dst6 >> 5;
   uint32_t b25, b19, b18, b14_17;
   addw_m_extra(unit, src1_bank, src1_num, src2_bank, 0, &b25, &b19, &b18, &b14_17);

   return c7x_encode_addw_m((c7x_addw_m_fields){
      .dst = dst_f,
      .src2 = src2_f,
      .src1 = src1_f,
      .op_bit31 = b31,
      .op_bit25 = b25,
      .op_bit19 = b19,
      .op_bit18 = b18,
      .op_bits14_17 = b14_17,
      .op_bits7_8 = 3u,
      .op_bit3 = 1u,
      .side = addw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── L/S immediate encoding ──────────────────────────────── */

static uint32_t
addw_ls_imm(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t imm, uint32_t cstx, uint32_t dst_bank,
            uint32_t dst_num, uint32_t packet_continue)
{
   int cross = is_cross(unit);
   int is_s = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X);
   uint32_t imm5 = imm & 0x1Fu;

   uint32_t src1_f = (src1_num & 0xFu) << 1;
   uint32_t src2_f = ((imm5 & 7u) << 2) | (cross ? 1u : ((uint32_t)alu_is_long(src1_bank) << 1));

   /* dst_f bit 2: CSTX extension flag */
   uint32_t bit2 = cstx;

   uint32_t dst_f = ((imm5 >> 3) & 1u) | (((imm5 >> 4) & 1u) << 1) | (bit2 << 2) | ((dst_num & 3u) << 3);

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   /* C-unit uses a distinct 7-bit opcode */
   uint32_t opcode;
   if (unit == THAMES_UNIT_C2 || unit == THAMES_UNIT_C2X)
      opcode = 0x23u;
   else
      opcode = is_s ? 0x61u : 0x60u;

   return c7x_encode_addw((c7x_addw_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 1u,
      .opcode = opcode,
      .creg = (top4 >> 1) & 7u,
      .z = top4 & 1u,
      .side = addw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── D-unit immediate encoding ───────────────────────────── */

static uint32_t
addw_d_imm(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t imm, uint32_t cstx, uint32_t dst_bank,
           uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t imm5 = imm & 0x1Fu;

   uint32_t src1_f = (src1_num & 0xFu) << 1;
   uint32_t src2_f = ((imm5 & 7u) << 2) | ((uint32_t)alu_is_d_bank(src1_bank) << 1);

   /* dst bit 2: CSTX extension flag */
   uint32_t bit2 = cstx;

   uint32_t dst_f = ((imm5 >> 3) & 1u) | (((imm5 >> 4) & 1u) << 1) | (bit2 << 2) | ((dst_num & 3u) << 3);

   uint32_t opcode = (unit == THAMES_UNIT_D1) ? 0x4Fu : 0x5Fu;
   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addw((c7x_addw_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 4u,
      .opcode = opcode,
      .creg = (top4 >> 1) & 7u,
      .z = top4 & 1u,
      .side = addw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── M-unit immediate encoding ───────────────────────────── */

static uint32_t
addw_m_imm(uint32_t unit, uint32_t src1_bank, uint32_t src1_num, uint32_t imm, uint32_t cstx, uint32_t dst_bank,
           uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t dst6 = addw_m_dst_field(dst_bank, dst_num);
   if (dst6 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();
   if (!addw_m_src_ok(src1_bank, src1_num, !is_cross(unit)))
      return THAMES_ENCODING_FAIL_WORD();

   uint32_t dst_f = dst6 & 0x1Fu;
   uint32_t src1_f = 1u; /* constant: flags immediate mode */
   uint32_t src2_f = imm & 0x1Fu;

   uint32_t b31 = dst6 >> 5;
   uint32_t b25, b19, b18, b14_17;
   addw_m_extra(unit, src1_bank, src1_num, 0, 1, &b25, &b19, &b18, &b14_17);
   b25 = cstx; /* override: CSTX extension flag */

   return c7x_encode_addw_m((c7x_addw_m_fields){
      .dst = dst_f,
      .src2 = src2_f,
      .src1 = src1_f,
      .op_bit31 = b31,
      .op_bit25 = b25,
      .op_bit19 = b19,
      .op_bit18 = b18,
      .op_bits14_17 = b14_17,
      .op_bits7_8 = 3u,
      .op_bit3 = 1u,
      .side = addw_side_bit(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── public entry point ──────────────────────────────────── */

thames_encoded
asm_ADDW(thames_unit unit, thames_reg src1_r, thames_src src2, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   /* ── immediate path ────────────────────────────────────── */
   if (src2.is_imm) {
      uint32_t cstx = (src2.imm < -16 || src2.imm > 15) ? 1u : 0u;
      uint32_t imm = src2.imm & 0x1Fu;
      uint32_t c0 = 0, c1 = 0;
      if (cstx) {
         uint32_t val = THAMES_CSTX_PRESENT | ((uint32_t)((uint64_t)src2.imm >> 5) & 0x7FFFFFFu);
         if (thames_cstx_slot(unit) == 0)
            c0 = val;
         else
            c1 = val;
      }

      if (is_m_unit(unit))
         return (thames_encoded){addw_m_imm(unit, src1_bank, src1_num, imm, cstx, dst_bank, dst_num, packet_continue),
                                 c0, c1};

      if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D2)
         return (thames_encoded){addw_d_imm(unit, src1_bank, src1_num, imm, cstx, dst_bank, dst_num, packet_continue),
                                 c0, c1};

      return (thames_encoded){addw_ls_imm(unit, src1_bank, src1_num, imm, cstx, dst_bank, dst_num, packet_continue), c0,
                              c1};
   }

   /* ── register-register path ────────────────────────────── */
   if (is_m_unit(unit))
      return (thames_encoded){
         addw_m_reg(unit, src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num, packet_continue), 0};

   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D2)
      return (thames_encoded){
         addw_d_reg(unit, src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num, packet_continue), 0};

   return (thames_encoded){
      addw_ls_reg(unit, src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num, packet_continue), 0};
}
