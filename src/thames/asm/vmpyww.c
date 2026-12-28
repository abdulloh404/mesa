/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// the low 32 bits of each product.
//
//   VMPYWW .unit src1, src2, dst
//   word = dst<<26 | src2<<20 | src1<<14 | opcode<<4 | unit<<1 | packet_continue
//
// .N2 is the .M2 unit code carrying an extra opcode bit, the same way the
// float VMPYSP encodes it:
//   .M2  opcode 0x190  unit 5
//   .N2  opcode 0x390  unit 5
// Both reach VB and VBM.

#include "vmpyww.h"
#include "c7x_encoder.h"
#include "vint_common.h"

thames_encoded
asm_VMPYWW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t opcode;
   uint32_t dst_field, src1_field, src2_field;

   switch (unit) {
   case THAMES_UNIT_M2:
      opcode = 0x190u;
      break;
   case THAMES_UNIT_N2:
      opcode = 0x390u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   dst_field = vint_dst_field(dst);
   src1_field = vint_src_field(src1, BANK_VBM);
   src2_field = vint_src_field(src2, BANK_VBM);
   if (dst_field == THAMES_VINT_BAD || src1_field == THAMES_VINT_BAD || src2_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vmpyww((c7x_vmpyww_fields){.dst = dst_field,
                                                                 .src2 = src2_field,
                                                                 .src1 = src1_field,
                                                                 .opcode = opcode,
                                                                 .unit = 5u,
                                                                 .packet_continue = packet_continue ? 1u : 0u}),
                           0, 0, 0};
}
