/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

/* Shared helpers for boolean ALU register-register instructions (ORW, ANDW, XORW).
 * These instructions share an identical reg-reg formula — only the low6
 * constants differ between mnemonics.
 *
 * Bit layout encoding macros (c7x_encode_*) remain per-mnemonic because
 * generate_c_encoders.py emits separate types.  This header provides:
 *   1. Bank / unit helper functions.
 *   2. alu_bool_compute_reg() — the unified formula returning raw field values.
 */

#ifndef ALU_BOOL_COMMON_H
#define ALU_BOOL_COMMON_H

#include "asm_common.h"

/* ── unit code (standard ALU units) ──────────────────────── */

static inline uint32_t
alu_unit_code(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
      return 0x0u;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      return 0x1u;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
      return 0x2u;
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      return 0x3u;
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M1X:
      return 0x4u;
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
      return 0x5u;
   case THAMES_UNIT_D1:
      return 0x6u;
   case THAMES_UNIT_D2:
      return 0x6u;
   default:
      return 0xffu;
   }
}

/* ── cross / M-unit predicates ───────────────────────────── */

static inline int
alu_is_cross(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1X:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S1X:
   case THAMES_UNIT_S2X:
   case THAMES_UNIT_M1X:
   case THAMES_UNIT_M2X:
      return 1;
   default:
      return 0;
   }
}

static inline int
alu_is_m_unit(thames_unit unit)
{
   return unit == THAMES_UNIT_M1 || unit == THAMES_UNIT_M1X || unit == THAMES_UNIT_M2 || unit == THAMES_UNIT_M2X;
}

/* ── result struct for the shared reg-reg formula ────────── */

/* top4 is C7X_BANK_HI_INVALID and unit is 0xff for operands with no
 * encoding; the caller checks both before building a word. */
typedef struct alu_bool_reg_fields {
   uint32_t top4;
   uint32_t opcode;
   uint32_t low6;
   uint32_t mid6;
   uint32_t high6;
   uint32_t unit;
   uint32_t packet_continue;
} alu_bool_reg_fields;

/* ── unified reg-reg formula ─────────────────────────────── *
 *
 * D1 (low6 = low6_d1, mid6 = (src1%4)<<4):
 *   opcode = (dst_num%4)<<4 | 8 | (src2_num/4)
 *   high6  = (src2_num%4)<<4 | (src1 is D-bank ? 8 : 0) | (src1_num/4)
 *
 * All other units (low6 = low6_other, mid6 = (src1%4)<<4 | 1):
 *   opcode = (dst_num%4)<<4 | opcode_lo
 *     opcode_lo = (src2 is long/mid ? 8 : 0) + src2_num/4
 *   high6  = (src2_num%4)<<4 | high6_low4 | (src1_num/4)
 *     high6_low4: cross→4, M same-side→(src1 mid?8:0), L/S→(src1 long?8:0)
 */

static inline alu_bool_reg_fields
alu_bool_compute_reg(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t low6_d1,
                     uint32_t low6_other, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t src2_bank = src2_r.bank, src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t uc = alu_unit_code(unit);
   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   uint32_t low6, mid6, opcode, high6;

   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D2) {
      /* D2 uses the same encoding as D1 but with low6 bit 2 set */
      low6 = (unit == THAMES_UNIT_D2) ? (low6_d1 | 0x04u) : low6_d1;
      mid6 = (src1_num % 4u) << 4;
      opcode = ((dst_num % 4u) << 4) | (alu_is_d_bank(src2_bank) ? 0x8u : 0u) | (src2_num / 4u);
      uint32_t d1_h6_off = (src1_bank == BANK_D) ? 0x8u : 0u;
      high6 = ((src2_num % 4u) << 4) | d1_h6_off | (src1_num / 4u);
   } else {
      low6 = low6_other;
      mid6 = ((src1_num % 4u) << 4) | 0x01u;

      int src2_ext = alu_is_long(src2_bank) || alu_is_mid(src2_bank);
      uint32_t opcode_lo = (src2_ext ? 8u : 0u) + (src2_num / 4u);
      opcode = ((dst_num % 4u) << 4) | opcode_lo;

      uint32_t high6_low4;
      if (alu_is_cross(unit))
         high6_low4 = 4u;
      else if (alu_is_m_unit(unit))
         high6_low4 = alu_is_mid(src1_bank) ? 8u : 0u;
      else /* L/S same-side */
         high6_low4 = alu_is_long(src1_bank) ? 8u : 0u;

      high6 = ((src2_num % 4u) << 4) | high6_low4 | (src1_num / 4u);
   }

   return (alu_bool_reg_fields){
      .top4 = top4,
      .opcode = opcode,
      .low6 = low6,
      .mid6 = mid6,
      .high6 = high6,
      .unit = uc,
      .packet_continue = packet_continue ? 1u : 0u,
   };
}

#endif /* ALU_BOOL_COMMON_H */
