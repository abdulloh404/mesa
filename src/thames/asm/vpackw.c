/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// of the two sources, which is the inverse of the VWUNPKDL and VWUNPKDH
// split:
// dst holds src2's lane 0, src1's lane 0, src2's lane 1, src1's lane 1, and
// so on.
//
//   VPACKW .S2 src1, src2, dst
//
// .S2 is the unit this driver spells; its second vector file is VBL.

#include "vpackw.h"
#include "c7x_encoder.h"
#include "vint_common.h"

thames_encoded
asm_VPACKW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field, src1_field, src2_field;

   if (unit != THAMES_UNIT_S2)
      return THAMES_ENCODING_FAIL();

   dst_field = vint_dst_field(dst);
   src1_field = vint_src_field(src1, BANK_VBL);
   src2_field = vint_src_field(src2, BANK_VBL);
   if (dst_field == THAMES_VINT_BAD || src1_field == THAMES_VINT_BAD || src2_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vpackw((c7x_vpackw_fields){.dst = dst_field,
                                                                 .src2 = src2_field,
                                                                 .src1 = src1_field,
                                                                 .opcode = 0x1c6u,
                                                                 .unit = 3u,
                                                                 .packet_continue = packet_continue ? 1u : 0u}),
                           0, 0, 0};
}
