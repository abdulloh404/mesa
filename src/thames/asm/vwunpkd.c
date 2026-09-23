/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// 32-bit lanes into 64-bit lanes.  VWUNPKDL takes the even lanes and
// VWUNPKDH the odd ones, so the two together carry all eight lanes of a
// vector and VPACKW puts the results back in place.
//
//   VWUNPKD{L,H} .C2 src, dst
//
// .C2 is the only unit, so its bits stay in the exact word.  The source
// reaches VB, VBM and the streaming engine.

#include "vwunpkd.h"
#include "c7x_encoder.h"
#include "vint_common.h"

thames_encoded
asm_VWUNPKDL(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field, src_field;

   if (unit != THAMES_UNIT_C2)
      return THAMES_ENCODING_FAIL();

   dst_field = vint_dst_field(dst);
   src_field = vint_src_field(src, BANK_VBM);
   if (dst_field == THAMES_VINT_BAD || src_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){
      c7x_encode_vwunpkdl(
         (c7x_vwunpkdl_fields){.dst = dst_field, .src = src_field, .packet_continue = packet_continue ? 1u : 0u}),
      0, 0, 0};
}

thames_encoded
asm_VWUNPKDH(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field, src_field;

   if (unit != THAMES_UNIT_C2)
      return THAMES_ENCODING_FAIL();

   dst_field = vint_dst_field(dst);
   src_field = vint_src_field(src, BANK_VBM);
   if (dst_field == THAMES_VINT_BAD || src_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){
      c7x_encode_vwunpkdh(
         (c7x_vwunpkdh_fields){.dst = dst_field, .src = src_field, .packet_continue = packet_continue ? 1u : 0u}),
      0, 0, 0};
}
