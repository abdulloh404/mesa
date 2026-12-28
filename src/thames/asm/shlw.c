/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// SHLW encoder.

#include "shlw.h"
#include "c7x_encoder.h"
#include "shift_common.h"

static uint32_t
shlw_dst_field(uint32_t bank, uint32_t num)
{
   if (bank == BANK_AL || bank == BANK_BL) {
      return 48u + num;
   }
   if (bank == BANK_BM || bank == BANK_AM) {
      return 32u + num;
   }
   if (bank == BANK_D) {
      return 16u + num;
   }
   return num;
}

thames_encoded
asm_SHLW(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t unit_code = shift_unit_code(unit);
   if (unit_code == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }

   if (imm > 0x3Fu) {
      return THAMES_ENCODING_FAIL();
   }

   if (unit == THAMES_UNIT_L1) {
      if (!((src_bank == BANK_A || src_bank == BANK_AL) &&
            (dst_bank == BANK_A || dst_bank == BANK_AL || dst_bank == BANK_D || dst_bank == BANK_AM))) {
         return THAMES_ENCODING_FAIL();
      }
   } else if (unit == THAMES_UNIT_L1X) {
      if (!(src_bank == BANK_B &&
            (dst_bank == BANK_A || dst_bank == BANK_AL || dst_bank == BANK_AM || dst_bank == BANK_D))) {
         return THAMES_ENCODING_FAIL();
      }
   } else if (unit == THAMES_UNIT_L2) {
      if (!((src_bank == BANK_B || src_bank == BANK_BL) &&
            (dst_bank == BANK_B || dst_bank == BANK_BL || dst_bank == BANK_BM))) {
         return THAMES_ENCODING_FAIL();
      }
   } else if (unit == THAMES_UNIT_L2X) {
      if (!(src_bank == BANK_A && (dst_bank == BANK_B || dst_bank == BANK_BL || dst_bank == BANK_BM))) {
         return THAMES_ENCODING_FAIL();
      }
   } else if (unit == THAMES_UNIT_S1) {
      if (!((src_bank == BANK_A || src_bank == BANK_AL) &&
            (dst_bank == BANK_A || dst_bank == BANK_AL || dst_bank == BANK_D))) {
         return THAMES_ENCODING_FAIL();
      }
   } else if (unit == THAMES_UNIT_S1X) {
      if (!(src_bank == BANK_B && (dst_bank == BANK_A || dst_bank == BANK_AL || dst_bank == BANK_D))) {
         return THAMES_ENCODING_FAIL();
      }
   } else if (unit == THAMES_UNIT_S2) {
      if (!((src_bank == BANK_B || src_bank == BANK_BL) &&
            (dst_bank == BANK_B || dst_bank == BANK_BL || dst_bank == BANK_BM))) {
         return THAMES_ENCODING_FAIL();
      }
   } else if (unit == THAMES_UNIT_S2X) {
      if (!(src_bank == BANK_A && dst_bank == BANK_BL)) {
         return THAMES_ENCODING_FAIL();
      }
   }

   uint32_t src_long = (src_bank == BANK_AL || src_bank == BANK_BL) ? 1u : 0u;

   return (thames_encoded){c7x_encode_shlw((c7x_shlw_fields){
                              .imm = imm,
                              .src1 = shift_src_field(unit, src_num),
                              .src_long = src_long,
                              .dst = shlw_dst_field(dst_bank, dst_num),
                              .unit = unit_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}