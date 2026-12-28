/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// CMPGEW encoder.

#include "cmpgew.h"
#include "c7x_encoder.h"
#include "cmp_common.h"

static int
cmpgew_src1_ok(uint32_t unit, uint32_t bank)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_S1:
      return bank == BANK_A || bank == BANK_AL;
   case THAMES_UNIT_L1X:
   case THAMES_UNIT_S1X:
      return bank == BANK_A || bank == BANK_AL || bank == BANK_B || bank == BANK_BL;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_S2:
      return bank == BANK_B || bank == BANK_BL;
   case THAMES_UNIT_L2X:
      return bank == BANK_A || bank == BANK_AL;
   default:
      return 0u;
   }
}

/* src2 comes from the native side (A/AL for L1/L1X/S1/S1X, B/BL for L2/L2X/S2) */
static int
cmpgew_src2_ok(uint32_t unit, uint32_t bank)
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

static int
cmpgew_dst_ok(uint32_t unit, uint32_t bank)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_S1:
      return bank == BANK_A || bank == BANK_AL || bank == BANK_AM || bank == BANK_D;
   case THAMES_UNIT_L1X:
   case THAMES_UNIT_S1X:
      return bank == BANK_A || bank == BANK_AL || bank == BANK_D;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S2:
      return bank == BANK_B || bank == BANK_BL || bank == BANK_BM;
   default:
      return 0u;
   }
}

thames_encoded
asm_CMPGEW(thames_unit unit, thames_reg src1_r, thames_src src2, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   if (!cmpgew_src1_ok(unit, src1_bank)) {
      return THAMES_ENCODING_FAIL();
   }
   if (!cmpgew_dst_ok(unit, dst_bank)) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t imm_mode = src2.is_imm ? 1u : 0u;
   int64_t imm_val = 0;
   uint32_t src2_bank = 0xffffffffu;
   uint32_t src2_num = 0u;

   if (imm_mode) {
      imm_val = src2.imm;
   } else {
      src2_bank = src2.reg.bank;
      src2_num = src2.reg.num;
      if (!cmpgew_src2_ok(unit, src2_bank)) {
         return THAMES_ENCODING_FAIL();
      }
   }

   uint32_t op_mode = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2) ? 0x1u : 0x0u;
   if (imm_mode) {
      op_mode |= 0x20u;
   }

   uint32_t flag25;
   if (imm_mode)
      flag25 = (imm_val < -16 || imm_val > 15) ? 1u : 0u;
   else
      flag25 = (src2_bank == BANK_AL || src2_bank == BANK_BL) ? 1u : 0u;

   uint32_t word = c7x_encode_cmpgew((c7x_cmpgew_fields){
      .dst_hi = cmp_dst_hi(dst_bank),
      .dst = cmp_dst_field(dst_bank, dst_num),
      .src2 = (uint32_t)(imm_mode ? (imm_val & 0x1F) : src2_num),
      .src1_long = (src1_bank == BANK_AL || src1_bank == BANK_BL) ? 1u : 0u,
      .src1_enc = (src1_num << 1) | 0x1u,
      .fixed_12 = 0u,
      .flag25 = flag25,
      .cross = (unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_L2X) ? 1u : 0u,
      .fixed_11 = 1u,
      .fixed_10 = 1u,
      .cross2 = 1u,
      .fixed_8 = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2) ? 1u : 0u,
      .op_mode = op_mode,
      .side = (unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S2) ? 1u : 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   if (imm_mode && flag25)
      return thames_make_cstx(word, unit, (uint32_t)((uint64_t)imm_val >> 5) & 0x7FFFFFFu);
   return (thames_encoded){word, 0, 0};
}