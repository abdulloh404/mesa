/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VPUTD encoder.

#include "vputd.h"
#include "c7x_encoder.h"

thames_encoded
asm_VPUTD(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst, uint32_t packet_continue)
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

   if (dst.bank != BANK_VB || dst.num > 15u) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t src_field = vput_src_field(src_bank, src_num);
   if (src_field == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t imm_code = ((imm >> 2) & 0xfu) << 4;
   imm_code |= (imm & 0x7u) << 2;

   return (thames_encoded){c7x_encode_vputd((c7x_vputd_fields){
                              .imm_code = imm_code,
                              .dst = dst.num,
                              .src = src_field,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
