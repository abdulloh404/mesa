/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// the low 64 bits of each product.
//
//   VMPYDD .N2 src1, src2, dst
//
// .N2 is the only unit that takes it: like VMPYWW's own .N2 form it is the
// .M2 unit code carrying an extra opcode bit.

#include "vmpydd.h"
#include "c7x_encoder.h"
#include "vint_common.h"

thames_encoded
asm_VMPYDD(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field, src1_field, src2_field;

   if (unit != THAMES_UNIT_N2)
      return THAMES_ENCODING_FAIL();

   dst_field = vint_dst_field(dst);
   src1_field = vint_src_field(src1, BANK_VBM);
   src2_field = vint_src_field(src2, BANK_VBM);
   if (dst_field == THAMES_VINT_BAD || src1_field == THAMES_VINT_BAD || src2_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vmpydd((c7x_vmpydd_fields){.dst = dst_field,
                                                                 .src2 = src2_field,
                                                                 .src1 = src1_field,
                                                                 .opcode = 0x3b6u,
                                                                 .unit = 5u,
                                                                 .packet_continue = packet_continue ? 1u : 0u}),
                           0, 0, 0};
}
