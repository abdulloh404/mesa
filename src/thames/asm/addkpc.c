/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "addkpc.h"
#include "c7x_encoder.h"

thames_encoded
asm_ADDKPC(thames_unit unit, uint32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t group;
   if (dst_bank == BANK_A)
      group = dst_num >> 2u;
   else if (dst_bank == BANK_D)
      group = (dst_num >> 2u) + 4u;
   else
      return THAMES_ENCODING_FAIL();

   uint32_t creg = group >> 1u;
   uint32_t z = group & 1u;
   uint32_t dst_field = 4u + 8u * (dst_num & 3u);

   uint32_t opcode;
   if (unit == THAMES_UNIT_D2)
      opcode = 0x1Fu;
   else if (unit == THAMES_UNIT_D1)
      opcode = 0x0Fu;
   else
      return THAMES_ENCODING_FAIL();

   uint32_t word = c7x_encode_addkpc((c7x_addkpc_fields){
      .dst = dst_field + ((imm >> 3) & 3u),
      .src1 = 0x1Fu,
      .src2 = (((imm >> 2) & 1u) << 4),
      .op_field = 0x8u,
      .opcode = opcode,
      .creg = creg,
      .z = z,
      .side = 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   return thames_make_cstx(word, unit, imm >> 5);
}