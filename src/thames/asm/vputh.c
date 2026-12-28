/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VPUTH encoder.

#include "vputh.h"
#include "c7x_encoder.h"

#define VPUTH_BASE_MASK  0x00003ffeu
#define VPUTH_EXACT_CUCR 0x000036aeu

thames_encoded
asm_VPUTH(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;

   if (unit != THAMES_UNIT_C2 && unit != THAMES_UNIT_C2X) {
      return THAMES_ENCODING_FAIL();
   }

   if (unit == THAMES_UNIT_C2 && src_bank != BANK_B && src_bank != BANK_BM) {
      return THAMES_ENCODING_FAIL();
   }

   if (unit == THAMES_UNIT_C2X && src_bank != BANK_A) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t src_field = vput_src_field(src_bank, src_num);
   if (src_field == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t dst_field = 0u;
   uint32_t imm_code = 0u;
   uint32_t base_mask = 0u;

   if (dst.bank == BANK_CUCR) {
      if (dst.num > 1u) {
         return THAMES_ENCODING_FAIL();
      }
      dst_field = imm & 0xfu;
      imm_code = (imm >> 4) | (dst.num << 2);
      base_mask = VPUTH_EXACT_CUCR & VPUTH_BASE_MASK;
   } else if (dst.bank == BANK_VB) {
      if (dst.num > 15u) {
         return THAMES_ENCODING_FAIL();
      }
      dst_field = dst.num;
      imm_code = ((imm >> 2) & 0xfu) << 4;
      imm_code |= (imm & 0x7u) << 2;
      base_mask = 0u;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t encoding = c7x_encode_vputh((c7x_vputh_fields){
      .imm_code = imm_code,
      .dst = dst_field,
      .src = src_field,
      .packet_continue = packet_continue ? 1u : 0u,
   });

   if (base_mask) {
      encoding = (encoding & ~VPUTH_BASE_MASK) | base_mask;
   }

   return (thames_encoded){encoding, 0};
}
