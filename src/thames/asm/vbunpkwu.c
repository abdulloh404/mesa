/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// into the register's 8 32-bit lanes.  A vector register is 32 bytes, so
// eight lanes is all of it; a loop sized from a wider figure walks off the
// end of its buffer.  This is the uint8 to int32 widening the quantized
// elementwise kernels need, in one instruction and with no control register
// to set up first.
//
//   VBUNPKWU .C2 src, dst
//   word = dst<<26 | src<<14 | 0x01f0000e | packet_continue
//
// .C2 is the only unit, so its bits stay in the constant.  The source
// reaches VB and VBM.

#include "vbunpkwu.h"
#include "c7x_encoder.h"
#include "vint_common.h"

thames_encoded
asm_VBUNPKWU(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field, src_field;

   if (unit != THAMES_UNIT_C2)
      return THAMES_ENCODING_FAIL();

   dst_field = vint_dst_field(dst);
   src_field = vint_src_field(src, BANK_VBM);
   if (dst_field == THAMES_VINT_BAD || src_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){
      c7x_encode_vbunpkwu(
         (c7x_vbunpkwu_fields){.dst = dst_field, .src = src_field, .packet_continue = packet_continue ? 1u : 0u}),
      0, 0, 0};
}
