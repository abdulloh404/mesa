/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

/* CMPEQW encoder
 * - Immediate form uses c7x_encode_cmpeqw_imm (unchanged).
 * - Register  form uses c7x_encode_cmpgtw with fixed_8 = 0.
 */

#include "cmpeqw.h"
#include "c7x_encoder.h"
#include "cmp_common.h"

/* ── unit group (immediate form) ──────────────────────── */

static uint32_t
cmpeqw_unit_group(thames_unit unit)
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

/* ── bank base (immediate form dst field) ─────────────── */

static uint32_t
cmpeqw_bank_base(uint32_t bank)
{
   if (bank == BANK_A || bank == BANK_B)
      return 0x00u;
   if (bank == BANK_D)
      return 0x20u;
   if (bank == BANK_AM || bank == BANK_BM)
      return 0x40u;
   if (bank == BANK_AL || bank == BANK_BL)
      return 0x60u;
   return 0xffffffffu;
}

static uint32_t
cmpeqw_dst_field_immediate(uint32_t bank, uint32_t num)
{
   uint32_t base = cmpeqw_bank_base(bank);
   if (base == 0xffffffffu)
      return 0xffffffffu;
   return base + (num * 2u);
}

/* ── src bank validation (register form) ──────────────── */

/* src1 is the cross-path operand on X-units */
static int
cmpeqw_src1_ok(thames_unit unit, uint32_t bank)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_S1:
      return bank == BANK_A || bank == BANK_AL;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_S2:
      return bank == BANK_B || bank == BANK_BL;
   case THAMES_UNIT_L1X:
   case THAMES_UNIT_S1X:
      return bank == BANK_A || bank == BANK_AL || bank == BANK_B || bank == BANK_BL;
   case THAMES_UNIT_L2X:
      return bank == BANK_A || bank == BANK_AL;
   default:
      return 0;
   }
}

/* src2 is the local-side operand on X-units */
static int
cmpeqw_src2_ok(thames_unit unit, uint32_t bank)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_S1:
   case THAMES_UNIT_L1X:
   case THAMES_UNIT_S1X:
      return bank == BANK_A || bank == BANK_AL;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S2:
      return bank == BANK_B || bank == BANK_BL;
   default:
      return 0;
   }
}

/* ── dst bank validation (register + immediate) ───────── */

static int
cmpeqw_dst_ok(thames_unit unit, uint32_t bank)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
      return bank == BANK_A || bank == BANK_AL || bank == BANK_AM || bank == BANK_D;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
      return bank == BANK_A || bank == BANK_AL || bank == BANK_AM || bank == BANK_D;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      return bank == BANK_B || bank == BANK_BL || bank == BANK_BM;
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      return bank == BANK_B || bank == BANK_BL || bank == BANK_BM;
   default:
      return 0;
   }
}

thames_encoded
asm_CMPEQW(thames_unit unit, thames_reg src1_r, thames_src src2, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t unit_group = cmpeqw_unit_group(unit);
   if (unit_group == 0xffffffffu)
      return THAMES_ENCODING_FAIL();

   /* ── immediate form ────────────────────────────── */
   if (src2.is_imm) {
      int64_t full_imm = src2.imm;
      int use_cstx = (full_imm < -16 || full_imm > 15);
      uint32_t imm5 = (uint32_t)full_imm & 0x1Fu;

      uint32_t dst_field = cmpeqw_dst_field_immediate(dst_bank, dst_num);
      if (dst_field == 0xffffffffu)
         return THAMES_ENCODING_FAIL();

      /* Bit 25 is the LSB of the dst field; set it for CSTX mode */
      if (use_cstx)
         dst_field |= 1u;

      uint32_t mode = 1u + ((src1_num & 0x3u) << 1);
      uint32_t imm_hi = (src1_num >> 2) & 0x3u;

      uint32_t is_x =
         (unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X);
      uint32_t imm_field = (imm5 << 2) | (is_x ? 0x1u : ((src1_bank == BANK_AL || src1_bank == BANK_BL) ? 0x2u : 0x0u));

      uint32_t word = c7x_encode_cmpeqw_imm((c7x_cmpeqw_imm_fields){
         .dst = dst_field,
         .src1 = imm_field,
         .imm_hi = imm_hi,
         .mode = mode,
         .is_long = 1u,
         .subop = 0x44u,
         .imm_lo = unit_group,
         .side = packet_continue ? 1u : 0u,
      });

      if (use_cstx) {
         uint32_t cstx_val = (uint32_t)((uint64_t)full_imm >> 5) & 0x7FFFFFFu;
         return thames_make_cstx(word, unit, cstx_val);
      }
      return (thames_encoded){word, 0, 0};
   }

   /* ── register form (uses CMPGTW layout, fixed_8=0) ─ */
   uint32_t src2_bank = src2.reg.bank;
   uint32_t src2_num = src2.reg.num;

   if (!cmpeqw_src1_ok(unit, src1_bank))
      return THAMES_ENCODING_FAIL();
   if (!cmpeqw_src2_ok(unit, src2_bank))
      return THAMES_ENCODING_FAIL();
   if (!cmpeqw_dst_ok(unit, dst_bank))
      return THAMES_ENCODING_FAIL();
   /* src1_enc is (src1_num<<1)|1 in a 5-bit field; bit 0 is the constant
    * flag, so src1_num above 15 loses its top bit and aliases. */
   if (src1_num > 15u)
      return THAMES_ENCODING_FAIL();

   uint32_t is_S = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S1X);
   uint32_t op_mode = is_S ? 0x01u : 0x00u;

   return (thames_encoded){
      c7x_encode_cmpgtw((c7x_cmpgtw_fields){
         .dst_hi = cmp_dst_hi(dst_bank),
         .dst = cmp_dst_field(dst_bank, dst_num),
         .src2 = src2_num,
         .src1_long = (src1_bank == BANK_AL || src1_bank == BANK_BL) ? 1u : 0u,
         .src1_enc = (src1_num << 1) | 0x1u,
         .fixed_12 = 1u,
         .flag25 = (src2_bank == BANK_AL || src2_bank == BANK_BL) ? 1u : 0u,
         .cross = (unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_L2X) ? 1u : 0u,
         .fixed_11 = 1u,
         .cross2 = 0u,
         .fixed_8 = 0u, /* CMPEQW differs from CMPGTW here */
         .op_mode = op_mode,
         .side = (unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S2) ? 1u : 0u,
         .packet_continue = packet_continue ? 1u : 0u,
      }),
      0};
}