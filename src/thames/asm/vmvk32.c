/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/vmvk32.py.

#include "vmvk32.h"
#include "c7x_encoder.h"

thames_encoded
asm_VMVK32(thames_unit unit, uint32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t dst_num = dst_r.num;

   uint32_t unit_code;
   if (unit == THAMES_UNIT_L2)
      unit_code = 1u;
   else if (unit == THAMES_UNIT_S2)
      unit_code = 3u;
   else
      return THAMES_ENCODING_FAIL();

   /* Two encoding modes based on a 10-bit signed immediate:
    *  - Signed 10-bit range [-512, 511] (standalone):
    *      eff_imm = imm & 0xFF  (low 8 bits)
    *      flag    = (imm >> 8) & 0x3  (top 2 bits of 10-bit signed)
    *  - Outside that range (needs CCEXT):
    *      eff_imm = imm & 0x1F  (low 5 bits)
    *      flag    = 0x0C
    */
   uint32_t eff_imm;
   uint32_t flag;
   imm &= 0xFFFFFFFFu;
   int32_t simm = (int32_t)imm;
   if (simm >= -512 && simm <= 511) {
      eff_imm = imm & 0xFFu;
      flag = (imm >> 8) & 0x3u;
   } else {
      eff_imm = imm & 0x1Fu;
      flag = 0x0Cu;
   }
   uint32_t operand_field = 0x18Au + (eff_imm << 10);
   uint32_t low6 = operand_field & 0x3Fu;
   uint32_t mid6 = (operand_field >> 6) & 0x3Fu;
   uint32_t high6 = (operand_field >> 12) & 0x3Fu;
   uint32_t opcode = ((dst_num & 0x3u) << 4) | flag;
   uint32_t top4 = c7x_vec_bank_hi(dst_r);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t word = c7x_encode_vmvk32((c7x_vmvk32_fields){
      .unknown_top4 = top4,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   if (flag == 0x0Cu)
      return thames_make_cstx(word, unit, imm >> 5);
   return (thames_encoded){word, 0, 0};
}
