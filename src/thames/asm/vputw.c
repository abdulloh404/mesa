/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VPUTW encoder.

#include "vputw.h"
#include "c7x_encoder.h"

#define VPUTW_BASE_MASK  0x00003ffeu
#define VPUTW_EXACT_CUCR 0x000036ceu

thames_encoded
asm_VPUTW(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst, uint32_t packet_continue)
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

   if (dst.bank == BANK_VB) {
      if (dst.num > 15u) {
         return THAMES_ENCODING_FAIL();
      }
      if (imm > 7u) {
         return THAMES_ENCODING_FAIL();
      }
      return (thames_encoded){c7x_encode_vputw((c7x_vputw_fields){
                                 .imm = imm,
                                 .vb = dst.num,
                                 .src = src_field,
                                 .packet_continue = packet_continue ? 1u : 0u,
                              }),
                              0};
   }

   if (dst.bank == BANK_CUCR) {
      if (dst.num > 7u) {
         return THAMES_ENCODING_FAIL();
      }
      uint32_t dst_field = imm & 0xfu;
      uint32_t imm_code = (imm >> 4) | (dst.num << 2);
      uint32_t encoding = VPUTW_EXACT_CUCR;
      encoding |= (imm_code & 0xffu) << 24;
      encoding |= (dst_field & 0xfu) << 20;
      encoding |= (src_field & 0x3fu) << 14;
      encoding |= (packet_continue ? 1u : 0u) << 0;
      return (thames_encoded){(encoding & ~VPUTW_BASE_MASK) | (VPUTW_EXACT_CUCR & VPUTW_BASE_MASK), 0};
   }

   return THAMES_ENCODING_FAIL();
}
