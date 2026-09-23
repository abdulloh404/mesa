/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/call.py.
//
// CALL uses a 27-bit op_field at bits [31:5] with base 0x1e at bits [4:0].
// op_field = ((offset >> 2) << 3) | 0x5
// encoding = (op_field << 5) | 0x1e

#include "call.h"
#include "c7x_encoder.h"

thames_encoded
asm_CALL(int32_t offset, uint32_t packet_continue)
{
   /* CALL is .B1 only, offset must be 4-byte aligned. */
   if (offset % 4 != 0)
      return THAMES_ENCODING_FAIL();

   uint32_t op_field = (uint32_t)(((offset >> 2) << 3) | 0x5);

   return (thames_encoded){c7x_encode_call((c7x_call_fields){
                              .op_field = op_field,
                           }),
                           0};
}
