/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

//
//   VADDW .unit src1, src2, dst
//   word = dst<<26 | src2<<20 | src1<<14 | opcode<<4 | unit<<1 | packet_continue
//
// opcode and unit code, and the second vector file each unit reaches:
//   .L2  0x1a  1  VBL
//   .S2  0x1a  3  VBL
//   .M2  0x1a  5  VBM
//   .C2  0x3a  7  VBM

#include "vaddw.h"
#include "c7x_encoder.h"
#include "vint_common.h"

thames_encoded
asm_VADDW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t opcode, unit_code, extra_bank;
   uint32_t dst_field, src1_field, src2_field;

   switch (unit) {
   case THAMES_UNIT_L2:
      opcode = 0x1au;
      unit_code = 1u;
      extra_bank = BANK_VBL;
      break;
   case THAMES_UNIT_S2:
      opcode = 0x1au;
      unit_code = 3u;
      extra_bank = BANK_VBL;
      break;
   case THAMES_UNIT_M2:
      opcode = 0x1au;
      unit_code = 5u;
      extra_bank = BANK_VBM;
      break;
   case THAMES_UNIT_C2:
      opcode = 0x3au;
      unit_code = 7u;
      extra_bank = BANK_VBM;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   dst_field = vint_dst_field(dst);
   src1_field = vint_src_field(src1, extra_bank);
   src2_field = vint_src_field(src2, extra_bank);
   if (dst_field == THAMES_VINT_BAD || src1_field == THAMES_VINT_BAD || src2_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vaddw((c7x_vaddw_fields){.dst = dst_field,
                                                               .src2 = src2_field,
                                                               .src1 = src1_field,
                                                               .opcode = opcode,
                                                               .unit = unit_code,
                                                               .packet_continue = packet_continue ? 1u : 0u}),
                           0, 0, 0};
}
