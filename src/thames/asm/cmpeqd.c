/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Register form: reuses c7x_encode_cmpgtd() with fixed_8 = 0.
// Immediate form: also uses c7x_encode_cmpgtd() with src2 = imm[4:0],
//   flag25 = imm[5] (6-bit signed immediate).

#include "cmpeqd.h"
#include "c7x_encoder.h"
#include "cmp_common.h"

/* ── src1 bank validation ────────────────────────────── */

static int
cmpeqd_src1_ok(thames_unit unit, uint32_t bank)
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
      return bank == BANK_A || bank == BANK_AL || bank == BANK_B || bank == BANK_BL;
   default:
      return 0;
   }
}

/* ── src2 bank validation (register form only) ───────── */

static int
cmpeqd_src2_ok(thames_unit unit, uint32_t bank)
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
      return bank == BANK_A || bank == BANK_AL;
   case THAMES_UNIT_L2X:
      return bank == BANK_B || bank == BANK_BL;
   default:
      return 0;
   }
}

/* ── dst bank validation ─────────────────────────────── */

static int
cmpeqd_dst_ok(thames_unit unit, uint32_t bank)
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
      return bank == BANK_B || bank == BANK_BL || bank == BANK_BM;
   default:
      return 0;
   }
}

thames_encoded
asm_CMPEQD(thames_unit unit, thames_reg src1_r, thames_src src2, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t side, is_cross;
   uint32_t op_mode;

   switch (unit) {
   case THAMES_UNIT_L1:
      op_mode = 0x10u;
      side = 0u;
      is_cross = 0u;
      break;
   case THAMES_UNIT_L2:
      op_mode = 0x10u;
      side = 1u;
      is_cross = 0u;
      break;
   case THAMES_UNIT_S1:
      op_mode = 0x11u;
      side = 0u;
      is_cross = 0u;
      break;
   case THAMES_UNIT_S2:
      op_mode = 0x11u;
      side = 1u;
      is_cross = 0u;
      break;
   case THAMES_UNIT_L1X:
      op_mode = 0x10u;
      side = 0u;
      is_cross = 1u;
      break;
   case THAMES_UNIT_L2X:
      op_mode = 0x10u;
      side = 1u;
      is_cross = 1u;
      break;
   case THAMES_UNIT_S1X:
      op_mode = 0x11u;
      side = 0u;
      is_cross = 1u;
      break;
   case THAMES_UNIT_S2X:
      op_mode = 0x11u;
      side = 1u;
      is_cross = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   if (!cmpeqd_src1_ok(unit, src1_bank))
      return THAMES_ENCODING_FAIL();
   if (!cmpeqd_dst_ok(unit, dst_bank))
      return THAMES_ENCODING_FAIL();

   if (src2.is_imm) {
      /* ── immediate form ─────────────────────────── */
      int64_t full_imm = src2.imm;
      int use_cstx = (full_imm < -16 || full_imm > 15);
      uint32_t imm5 = (uint32_t)full_imm & 0x1Fu;

      /* Immediate: use op_mode 0x30/0x31 */
      uint32_t is_S =
         (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X);
      uint32_t imm_op_mode = 0x30u | (is_S ? 1u : 0u);

      uint32_t word = c7x_encode_cmpgtd((c7x_cmpgtd_fields){
         .dst_hi = cmp_dst_hi(dst_bank),
         .dst = cmp_dst_field(dst_bank, dst_num),
         .src2 = imm5,
         .src1_long = (src1_bank == BANK_AL || src1_bank == BANK_BL) ? 1u : 0u,
         .src1_enc = (src1_num << 1) | 0x1u,
         .fixed_12 = 1u,
         .flag25 = use_cstx ? 1u : 0u,
         .cross = is_cross,
         .fixed_11 = 1u,
         .cross2 = 0u,
         .fixed_8 = 0u,
         .op_mode = imm_op_mode,
         .side = side,
         .packet_continue = packet_continue ? 1u : 0u,
      });

      if (use_cstx)
         return thames_make_cstx(word, unit, (uint32_t)((uint64_t)full_imm >> 5) & 0x7FFFFFFu);
      return (thames_encoded){word, 0, 0};
   }

   /* ── register form ──────────────────────────────── */
   uint32_t src2_bank = src2.reg.bank;
   uint32_t src2_num = src2.reg.num;

   if (!cmpeqd_src2_ok(unit, src2_bank))
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_cmpgtd((c7x_cmpgtd_fields){
                              .dst_hi = cmp_dst_hi(dst_bank),
                              .dst = cmp_dst_field(dst_bank, dst_num),
                              .src2 = src2_num,
                              .src1_long = (src1_bank == BANK_AL || src1_bank == BANK_BL) ? 1u : 0u,
                              .src1_enc = (src1_num << 1) | 0x1u,
                              .fixed_12 = 1u,
                              .flag25 = (src2_bank == BANK_AL || src2_bank == BANK_BL) ? 1u : 0u,
                              .cross = is_cross,
                              .fixed_11 = 1u,
                              .cross2 = 0u,
                              .fixed_8 = 0u,
                              .op_mode = op_mode,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
