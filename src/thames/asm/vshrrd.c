/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// with rounding: the lane is (v + (1 << (imm - 1))) >> imm, so an immediate
// of 31 is exactly the nudge and shift TFLite's requantization applies to a
// 32x32 product.
//
//   VSHRRD .unit src, imm, dst
//
// The count occupies the field a three-operand form uses for src2, and the
// unit selects the opcode and the unit code; both reach VBL as their second
// vector file:
//   .L2  opcode 0x37e  unit 1
//   .S2  opcode 0x37c  unit 3

#include "vshrrd.h"
#include "c7x_encoder.h"
#include "vint_common.h"

thames_encoded
asm_VSHRRD(thames_unit unit, thames_reg src, uint32_t imm, thames_reg dst, uint32_t packet_continue)
{
   uint32_t opcode, unit_code;
   uint32_t dst_field, src_field;

   switch (unit) {
   case THAMES_UNIT_L2:
      opcode = 0x37eu;
      unit_code = 1u;
      break;
   case THAMES_UNIT_S2:
      opcode = 0x37cu;
      unit_code = 3u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   dst_field = vint_dst_field(dst);
   src_field = vint_src_field(src, BANK_VBL);
   if (dst_field == THAMES_VINT_BAD || src_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vshrrd((c7x_vshrrd_fields){.dst = dst_field,
                                                                 .imm = imm,
                                                                 .src1 = src_field,
                                                                 .opcode = opcode,
                                                                 .unit = unit_code,
                                                                 .packet_continue = packet_continue ? 1u : 0u}),
                           0, 0, 0};
}
