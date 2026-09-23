/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// with rounding, the count taken per lane from a vector of 32-bit lanes.  A
// lane is (v + (1 << (n - 1))) >> n, and a count of zero leaves the lane
// alone.
//
//   VSHRRW .unit src, shift, dst
//
// Opcode 0x378 on both units; the unit code selects .L2 or .S2 and both
// reach VBL as their second vector file.  The immediate form puts the count
// in the field the three-operand form uses for src2 and carries opcode 0x37a
// on .L2.

#include "vshrrw.h"
#include "c7x_encoder.h"
#include "vint_common.h"

thames_encoded
asm_VSHRRW(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t packet_continue)
{
   uint32_t unit_code;
   uint32_t dst_field, src_field, shift_field;

   switch (unit) {
   case THAMES_UNIT_L2:
      unit_code = 1u;
      break;
   case THAMES_UNIT_S2:
      unit_code = 3u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   dst_field = vint_dst_field(dst);
   src_field = vint_src_field(src, BANK_VBL);
   shift_field = vint_src_field(shift, BANK_VBL);
   if (dst_field == THAMES_VINT_BAD || src_field == THAMES_VINT_BAD || shift_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vshrrw((c7x_vshrrw_fields){.dst = dst_field,
                                                                 .src2 = shift_field,
                                                                 .src1 = src_field,
                                                                 .opcode = 0x378u,
                                                                 .unit = unit_code,
                                                                 .packet_continue = packet_continue ? 1u : 0u}),
                           0, 0, 0};
}

thames_encoded
asm_VSHRRW_I(thames_unit unit, thames_reg src, uint32_t imm, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field, src_field;

   if (unit != THAMES_UNIT_L2)
      return THAMES_ENCODING_FAIL();

   dst_field = vint_dst_field(dst);
   src_field = vint_src_field(src, BANK_VBL);
   if (dst_field == THAMES_VINT_BAD || src_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vshrrwi((c7x_vshrrwi_fields){.dst = dst_field,
                                                                   .imm = imm,
                                                                   .src1 = src_field,
                                                                   .opcode = 0x37au,
                                                                   .unit = 1u,
                                                                   .packet_continue = packet_continue ? 1u : 0u}),
                           0, 0, 0};
}
