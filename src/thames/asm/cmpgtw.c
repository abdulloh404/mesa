/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// CMPGTW encoder.

#include "cmpgtw.h"
#include "c7x_encoder.h"
#include "cmp_common.h"

static int
cmpgtw_src1_ok(uint32_t unit, uint32_t bank)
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
   case THAMES_UNIT_S2X:
      return bank == BANK_A || bank == BANK_AL;
   default:
      return 0u;
   }
}

static int
thames_src_ok(uint32_t unit, uint32_t bank)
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
   case THAMES_UNIT_S2X:
      return bank == BANK_B || bank == BANK_BL;
   default:
      return 0u;
   }
}

static int
cmpgtw_dst_ok(uint32_t unit, uint32_t bank)
{
   switch (unit) {
   case THAMES_UNIT_L1:
      return bank == BANK_A || bank == BANK_AL || bank == BANK_AM || bank == BANK_D;
   case THAMES_UNIT_S1:
      return bank == BANK_A || bank == BANK_AL || bank == BANK_AM || bank == BANK_D;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      return bank == BANK_B || bank == BANK_BL || bank == BANK_BM;
   case THAMES_UNIT_L1X:
      return bank == BANK_A || bank == BANK_AL || bank == BANK_D;
   case THAMES_UNIT_S1X:
      return bank == BANK_A;
   default:
      return 0u;
   }
}

thames_encoded
asm_CMPGTW(thames_unit unit, thames_reg src1_r, thames_src src2, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   if (!cmpgtw_src1_ok(unit, src1_bank)) {
      return THAMES_ENCODING_FAIL();
   }
   if (!cmpgtw_dst_ok(unit, dst_bank)) {
      return THAMES_ENCODING_FAIL();
   }
   /* src1_enc is (src1_num<<1)|1 in a 5-bit field; bit 0 is the constant
    * flag, so src1_num above 15 loses its top bit and aliases. */
   if (src1_num > 15u) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t imm_mode = src2.is_imm ? 1u : 0u;
   uint32_t imm_val = 0u;
   uint32_t src2_num = 0u;
   uint32_t src2_bank = 0xffffffffu;

   if (imm_mode) {
      imm_val = (uint32_t)src2.imm;
   } else {
      src2_bank = src2.reg.bank;
      src2_num = src2.reg.num;
      if (!thames_src_ok(unit, src2_bank)) {
         return THAMES_ENCODING_FAIL();
      }
   }

   uint32_t op_mode =
      (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X) ? 0x01u
                                                                                                               : 0x00u;
   if (imm_mode) {
      op_mode |= 0x20u;
   }

   uint32_t flag25;
   if (imm_mode)
      flag25 = (src2.imm < -16 || src2.imm > 15) ? 1u : 0u;
   else
      flag25 = (src2_bank == BANK_AL || src2_bank == BANK_BL) ? 1u : 0u;

   uint32_t word = c7x_encode_cmpgtw((c7x_cmpgtw_fields){
      .dst_hi = cmp_dst_hi(dst_bank),
      .dst = cmp_dst_field(dst_bank, dst_num),
      .src2 = imm_mode ? (imm_val & 0x1Fu) : src2_num,
      .src1_long = (src1_bank == BANK_AL || src1_bank == BANK_BL) ? 1u : 0u,
      .src1_enc = (src1_num << 1) | 0x1u,
      .fixed_12 = 1u,
      .flag25 = flag25,
      .cross =
         (unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S2X)
            ? 1u
            : 0u,
      .fixed_11 = 1u,
      .cross2 = 0u,
      .fixed_8 = 1u,
      .op_mode = op_mode,
      .side = (unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S2X)
                 ? 1u
                 : 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   if (imm_mode && flag25)
      return thames_make_cstx(word, unit, (uint32_t)((uint64_t)src2.imm >> 5) & 0x7FFFFFFu);
   return (thames_encoded){word, 0, 0};
}