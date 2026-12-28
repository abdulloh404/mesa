/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "addd.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── REG: D1 ─────────────────────────────────────────────── */

static uint32_t
addd_reg_d1(uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num, uint32_t dst_bank,
            uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t is_D_src1 = (src1_bank == BANK_D) ? 1u : 0u;
   uint32_t is_D_src2 = (src2_bank == BANK_D) ? 1u : 0u;

   uint32_t dst_f = ((dst_num & 3u) << 3) | (is_D_src2 << 2) | ((src2_num >> 3) & 1u);
   uint32_t src1_f = (src1_num << 1);
   uint32_t src2_f = ((src2_num & 7u) << 2) | (is_D_src1 << 1);

   if (!alu_d_unit_dst_reachable(dst_bank))
      return THAMES_ENCODING_FAIL_WORD();

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd((c7x_addd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x4u,
      .opcode = 0x2Fu,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── REG: D2 ─────────────────────────────────────────────── */

static uint32_t
addd_reg_d2(uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num, uint32_t dst_bank,
            uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t is_D_src1 = (src1_bank == BANK_D) ? 1u : 0u;
   uint32_t is_D_src2 = (src2_bank == BANK_D) ? 1u : 0u;

   uint32_t dst_f = ((dst_num & 3u) << 3) | (is_D_src2 << 2) | ((src2_num >> 3) & 1u);
   uint32_t src1_f = (src1_num << 1);
   uint32_t src2_f = ((src2_num & 7u) << 2) | (is_D_src1 << 1);

   if (!alu_d_unit_dst_reachable(dst_bank))
      return THAMES_ENCODING_FAIL_WORD();

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd((c7x_addd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x4u,
      .opcode = 0x3Fu,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── helper: check if bank is "special" for the given unit class ── */

static inline uint32_t
is_special(uint32_t bank, uint32_t spec_a, uint32_t spec_b)
{
   return (bank == spec_a || bank == spec_b) ? 1u : 0u;
}

/* ── REG: generic (L/S/M units) ──────────────────────────── */

static uint32_t
addd_reg_generic(uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num, uint32_t dst_bank,
                 uint32_t dst_num, uint32_t spec_a, uint32_t spec_b, uint32_t opcode, uint32_t side,
                 uint32_t packet_continue)
{
   uint32_t dst_f = ((dst_num & 3u) << 3) | (is_special(src2_bank, spec_a, spec_b) << 2) | ((src2_num >> 3) & 1u);
   uint32_t src1_f = (src1_num << 1);
   uint32_t src2_f = (src2_num << 2) | (is_special(src1_bank, spec_a, spec_b) << 1);

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd((c7x_addd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x0u,
      .opcode = opcode,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = side,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── IMM: generic (L/S/M units) ──────────────────────────── */

static uint32_t
addd_imm_generic(uint32_t src1_bank, uint32_t src1_num, uint32_t dst_bank, uint32_t dst_num, uint32_t imm5,
                 uint32_t cstx, uint32_t spec_a, uint32_t spec_b, uint32_t opcode, uint32_t side,
                 uint32_t packet_continue)
{
   uint32_t dst_f = ((dst_num & 3u) << 3) | (cstx << 2) | (imm5 >> 3);
   uint32_t src1_f = (src1_num << 1);
   uint32_t src2_f = ((imm5 & 7u) << 2) | (is_special(src1_bank, spec_a, spec_b) << 1);

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd((c7x_addd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x1u,
      .opcode = opcode,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = side,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── REG: M1X / M2X ──────────────────────────────────────── */

/* Bits 31..26 of an M-unit destination: a two-bit bank code (base 0, D 1,
 * mid 2, long 3) above the four-bit register number.  The wide nibble is
 * exactly that code above the top two bits of the number, and it already
 * refuses a vector bank and a number past fifteen. */
static uint32_t
addd_m_dst_field(uint32_t dst_bank, uint32_t dst_num)
{
   uint32_t hi = c7x_scalar_bank_hi_wide((thames_reg){dst_bank, dst_num});
   if (hi == C7X_BANK_HI_INVALID)
      return C7X_BANK_HI_INVALID;
   return (hi << 2) | (dst_num & 3u);
}

/* An M-unit source names the unit's own file or the mid file beside it, with
 * four bits of register number; a cross source reaches the plain file only. */
static int
addd_m_src_ok(uint32_t bank, uint32_t num, int allow_mid)
{
   if (num > 15u)
      return 0;
   if (bank == BANK_AM || bank == BANK_BM)
      return allow_mid;
   return bank == BANK_A || bank == BANK_B;
}

static uint32_t
addd_reg_mx(uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num, uint32_t dst_bank,
            uint32_t dst_num, uint32_t side, uint32_t packet_continue)
{
   uint32_t dst6 = addd_m_dst_field(dst_bank, dst_num);
   if (dst6 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();
   if (!addd_m_src_ok(src1_bank, src1_num, 0) || !addd_m_src_ok(src2_bank, src2_num, 1))
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd_m((c7x_addd_m_fields){
      .dst = dst6 & 0x1Fu,
      .src1 = 0u,
      .src2 = src2_num & 0x1Fu,
      .op_bit31 = dst6 >> 5,
      .op_bit25 = (src2_bank == BANK_AM || src2_bank == BANK_BM) ? 1u : 0u,
      .op_bit19 = 0u,
      .op_bit18 = 1u,
      .op_bits14_17 = src1_num & 0xFu,
      .op_bits7_8 = 0x3u,
      .op_bit6 = 0x1u,
      .op_bit3 = 0x1u,
      .side = side,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── IMM: D1 ─────────────────────────────────────────────── */

static uint32_t
addd_imm_d1(uint32_t src1_bank, uint32_t src1_num, uint32_t dst_bank, uint32_t dst_num, uint32_t imm5, uint32_t cstx,
            uint32_t packet_continue)
{
   uint32_t is_D_src1 = (src1_bank == BANK_D) ? 1u : 0u;

   uint32_t imm4 = (imm5 >> 4) & 1u;
   uint32_t dst_f = ((dst_num & 3u) << 3) | (cstx << 2) | (imm4 << 1) | ((imm5 >> 3) & 1u);
   uint32_t src1_f = (src1_num << 1);
   uint32_t src2_f = ((imm5 & 7u) << 2) | (is_D_src1 << 1);

   if (!alu_d_unit_dst_reachable(dst_bank))
      return THAMES_ENCODING_FAIL_WORD();

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd((c7x_addd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x4u,
      .opcode = 0x6Fu,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── IMM: D2 ─────────────────────────────────────────────── */

static uint32_t
addd_imm_d2(uint32_t src1_bank, uint32_t src1_num, uint32_t dst_bank, uint32_t dst_num, uint32_t imm, uint32_t cstx,
            uint32_t packet_continue)
{
   uint32_t imm5 = imm & 0x1Fu;
   uint32_t is_D_src1 = (src1_bank == BANK_D) ? 1u : 0u;

   uint32_t imm4 = (imm5 >> 4) & 1u;
   uint32_t dst_f = ((dst_num & 3u) << 3) | (cstx << 2) | (imm4 << 1) | ((imm5 >> 3) & 1u);
   uint32_t src1_f = (src1_num << 1);
   uint32_t src2_f = ((imm5 & 7u) << 2) | (is_D_src1 << 1);

   if (!alu_d_unit_dst_reachable(dst_bank))
      return THAMES_ENCODING_FAIL_WORD();

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd((c7x_addd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x4u,
      .opcode = 0x7Fu,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── IMM: L1X crosspath ─────────────────────────────────── */

static uint32_t
addd_imm_l1x(uint32_t src1_bank, uint32_t src1_num, uint32_t dst_bank, uint32_t dst_num, uint32_t imm5, uint32_t cstx,
             uint32_t packet_continue)
{
   /* L1X crosspath: src1 is the cross-path B register, dst the D/BL-bank
    * result.  src2_f bit0 = crosspath flag; src1_f = src1 num << 1. */
   (void)src1_bank;
   uint32_t dst_f = ((dst_num & 3u) << 3) | (cstx << 2) | (imm5 >> 3);
   uint32_t src1_f = (src1_num << 1u);
   uint32_t src2_f = ((imm5 & 7u) << 2) | 1u;

   if (!alu_d_unit_dst_reachable(dst_bank))
      return THAMES_ENCODING_FAIL_WORD();

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd((c7x_addd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x1u,
      .opcode = 0x70u,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── REG: L2X crosspath ──────────────────────────────────── */

static uint32_t
addd_reg_l2x(uint32_t src1_bank, uint32_t src1_num, uint32_t src2_bank, uint32_t src2_num, uint32_t dst_bank,
             uint32_t dst_num, uint32_t packet_continue)
{
   /* L2X crosspath (same shape as L1X): src1 is the cross-path A register,
    * src2 the non-cross BL input, dst the B/BL-bank result.
    *
    * The generic L2 formula applies, but with src2_f bit0 = 1 (crosspath flag).
    */
   uint32_t dst_f = ((dst_num & 3u) << 3) | (is_special(src2_bank, BANK_AL, BANK_BL) << 2) | ((src2_num >> 3) & 1u);
   uint32_t src1_f = (src1_num << 1u);
   uint32_t src2_f = (src2_num << 2) | 1u; /* bit0=1: crosspath flag */

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd((c7x_addd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x0u,
      .opcode = 0x70u,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = 1u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── IMM: L2X crosspath ──────────────────────────────────── */

static uint32_t
addd_imm_l2x(uint32_t src1_bank, uint32_t src1_num, uint32_t dst_bank, uint32_t dst_num, uint32_t imm5, uint32_t cstx,
             uint32_t packet_continue)
{
   /* L2X crosspath: src1 is the cross-path A register, dst the B/BL-bank
    * result.  src2_f bit0 = 1 (crosspath flag); src1_f = src1 num << 1.
    */
   (void)src1_bank;
   uint32_t dst_f = ((dst_num & 3u) << 3) | (cstx << 2) | (imm5 >> 3);
   uint32_t src1_f = (src1_num << 1u);
   uint32_t src2_f = ((imm5 & 7u) << 2) | 1u;

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_addd((c7x_addd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x1u,
      .opcode = 0x70u,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = 1u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── public entry point ──────────────────────────────────── */

thames_encoded
asm_ADDD(thames_unit tunit, thames_reg src1_r, thames_src src2, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   /* ── immediate path ────────────────────────────────────── */
   if (src2.is_imm) {
      uint32_t imm = src2.imm & 0x1FFu;
      uint32_t cstx = (src2.imm < -16 || src2.imm > 15) ? 1u : 0u;
      uint32_t c0 = 0, c1 = 0;
      if (cstx) {
         uint32_t val = THAMES_CSTX_PRESENT | ((uint32_t)((uint64_t)src2.imm >> 5) & 0x7FFFFFFu);
         if (thames_cstx_slot(tunit) == 0)
            c0 = val;
         else
            c1 = val;
      }

      switch (tunit) {
      case THAMES_UNIT_D1:
         return (thames_encoded){
            addd_imm_d1(src1_bank, src1_num, dst_bank, dst_num, imm & 0x1Fu, cstx, packet_continue), c0, c1};
      case THAMES_UNIT_D2:
         return (thames_encoded){addd_imm_d2(src1_bank, src1_num, dst_bank, dst_num, imm, cstx, packet_continue), c0,
                                 c1};
      case THAMES_UNIT_L1:
         return (thames_encoded){addd_imm_generic(src1_bank, src1_num, dst_bank, dst_num, imm & 0x1Fu, cstx, BANK_AL,
                                                  BANK_BL, 0x70u, 0u, packet_continue),
                                 c0, c1};
      case THAMES_UNIT_L2:
         return (thames_encoded){addd_imm_generic(src1_bank, src1_num, dst_bank, dst_num, imm & 0x1Fu, cstx, BANK_AL,
                                                  BANK_BL, 0x70u, 1u, packet_continue),
                                 c0, c1};
      case THAMES_UNIT_S1:
         return (thames_encoded){addd_imm_generic(src1_bank, src1_num, dst_bank, dst_num, imm & 0x1Fu, cstx, BANK_AL,
                                                  BANK_BL, 0x71u, 0u, packet_continue),
                                 c0, c1};
      case THAMES_UNIT_S2:
         return (thames_encoded){addd_imm_generic(src1_bank, src1_num, dst_bank, dst_num, imm & 0x1Fu, cstx, BANK_AL,
                                                  BANK_BL, 0x71u, 1u, packet_continue),
                                 c0, c1};
      case THAMES_UNIT_M1:
         return (thames_encoded){addd_imm_generic(src1_bank, src1_num, dst_bank, dst_num, imm & 0x1Fu, cstx, BANK_AM,
                                                  BANK_BM, 0x72u, 0u, packet_continue),
                                 c0, c1};
      case THAMES_UNIT_M2:
         return (thames_encoded){addd_imm_generic(src1_bank, src1_num, dst_bank, dst_num, imm & 0x1Fu, cstx, BANK_AM,
                                                  BANK_BM, 0x72u, 1u, packet_continue),
                                 c0, c1};
      case THAMES_UNIT_L1X:
         return (thames_encoded){
            addd_imm_l1x(src1_bank, src1_num, dst_bank, dst_num, imm & 0x1Fu, cstx, packet_continue), c0, c1};
      case THAMES_UNIT_L2X:
         return (thames_encoded){
            addd_imm_l2x(src1_bank, src1_num, dst_bank, dst_num, imm & 0x1Fu, cstx, packet_continue), c0, c1};
      default:
         return THAMES_ENCODING_FAIL();
      }
   }

   /* ── register-register path ────────────────────────────── */
   switch (tunit) {
   case THAMES_UNIT_D1:
      return (thames_encoded){
         addd_reg_d1(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num, packet_continue), 0};
   case THAMES_UNIT_L1:
      return (thames_encoded){addd_reg_generic(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num,
                                               BANK_AL, BANK_BL, 0x70u, 0u, packet_continue),
                              0};
   case THAMES_UNIT_L2:
      return (thames_encoded){addd_reg_generic(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num,
                                               BANK_AL, BANK_BL, 0x70u, 1u, packet_continue),
                              0};
   case THAMES_UNIT_S1:
      return (thames_encoded){addd_reg_generic(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num,
                                               BANK_AL, BANK_BL, 0x71u, 0u, packet_continue),
                              0};
   case THAMES_UNIT_S2:
      return (thames_encoded){addd_reg_generic(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num,
                                               BANK_AL, BANK_BL, 0x71u, 1u, packet_continue),
                              0};
   case THAMES_UNIT_M1:
      return (thames_encoded){addd_reg_generic(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num,
                                               BANK_AM, BANK_BM, 0x72u, 0u, packet_continue),
                              0};
   case THAMES_UNIT_M2:
      return (thames_encoded){addd_reg_generic(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num,
                                               BANK_AM, BANK_BM, 0x72u, 1u, packet_continue),
                              0};
   case THAMES_UNIT_D2:
      return (thames_encoded){
         addd_reg_d2(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num, packet_continue), 0};
   case THAMES_UNIT_M1X:
      return (thames_encoded){
         addd_reg_mx(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num, 0u, packet_continue), 0};
   case THAMES_UNIT_M2X:
      return (thames_encoded){
         addd_reg_mx(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num, 1u, packet_continue), 0};
   case THAMES_UNIT_L2X:
      return (thames_encoded){
         addd_reg_l2x(src1_bank, src1_num, src2.reg.bank, src2.reg.num, dst_bank, dst_num, packet_continue), 0};
   default:
      return THAMES_ENCODING_FAIL();
   }
}
