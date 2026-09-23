/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/extv.py.

#include "extv.h"
#include "c7x_encoder.h"

thames_encoded
asm_EXTV(thames_unit unit, uint32_t src_num, uint32_t imm1, uint32_t imm2, uint32_t imm3, uint32_t dst_num,
         uint32_t packet_continue)
{
   uint32_t unit_code;
   if (unit == THAMES_UNIT_L2)
      unit_code = 0x1u;
   else if (unit == THAMES_UNIT_S2)
      unit_code = 0x3u;
   else
      return THAMES_ENCODING_FAIL();

   uint32_t low6 = 0x0Eu;
   uint32_t mid6 = 0x03u + ((src_num & 3u) << 4);
   uint32_t high6 = 0x08u + ((imm1 & 0x3u) << 4) + (src_num >> 2);
   uint32_t opcode = 0x08u + (dst_num << 4) + (imm1 >> 2);

   uint32_t word = c7x_encode_extv((c7x_extv_fields){
      .unknown_top4 = 0xCu,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   uint32_t cstx_val = imm2 | (imm3 << 8);
   return thames_make_cstx(word, unit, cstx_val);
}

thames_encoded
asm_EXTV_VB(thames_unit unit, uint32_t vb_num, uint32_t imm1, uint32_t imm2, uint32_t imm3, uint32_t dst_num,
            uint32_t dst_bank_code, uint32_t packet_continue)
{
   uint32_t unit_code;
   if (unit == THAMES_UNIT_L2)
      unit_code = 0x1u;
   else if (unit == THAMES_UNIT_S2)
      unit_code = 0x3u;
   else
      return THAMES_ENCODING_FAIL();

   uint32_t low6 = 0x0Eu;
   uint32_t mid6 = 0x03u + ((vb_num & 3u) << 4u);
   uint32_t high6 = ((imm1 & 3u) << 4u) + (vb_num >> 2u);
   uint32_t opcode = 0x08u + ((dst_num & 3u) << 4u) + (imm1 >> 2u);
   uint32_t top4 = dst_bank_code + (dst_num >> 2u);

   uint32_t word = c7x_encode_extv((c7x_extv_fields){
      .unknown_top4 = top4,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   uint32_t cstx_val = imm2 | (imm3 << 8);
   return thames_make_cstx(word, unit, cstx_val);
}
