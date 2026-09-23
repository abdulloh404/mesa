/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VDUPH: duplicate scalar register into all 16-bit lanes of a vector register.
//
// Forms:
//   VDUPH .L2  BLn, VBx      – BL-bank src on L unit
//   VDUPH .L2  Bn,  VBx      – B-bank src on L unit
//   VDUPH .S2  BLn, VBx      – BL-bank src on S unit
//   VDUPH .S2  Bn,  VBx      – B-bank src on S unit
//
// Encoding (same as VDUPW, but bit6=1/bit7=0 instead of bit7=1/bit6=0):
//   bits[31:26] = dst_vbf  (VB_n = n, VBL_n = 0x30+n)
//   bits[25:22] = 0
//   bits[21:18] = 6 (BANK_BL) or 4 (BANK_B)
//   bits[17:14] = src_num (4 bits)
//   bits[13:8]  = 0
//   bits[7]     = 0  (constant, differs from VDUPW)
//   bits[6]     = 1  (constant, differs from VDUPW)
//   bits[5:3]   = 0
//   bits[2]     = 1 if S-unit, 0 if L-unit
//   bits[1]     = 1  (constant)
//   bits[0]     = packet_continue

#include "vduph.h"
#include <stdint.h>
#include "c7x_encoder.h"

thames_encoded
asm_VDUPH(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   uint32_t src_bank_code;
   if (src.bank == BANK_BL) {
      src_bank_code = 6u;
   } else if (src.bank == BANK_B) {
      src_bank_code = 4u;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t dst_vbf;
   if (dst.bank == BANK_VB) {
      dst_vbf = dst.num;
   } else if (dst.bank == BANK_VBL) {
      dst_vbf = 0x30u + dst.num;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t unit_s = (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2) ? 1u : 0u;

   return (thames_encoded){c7x_encode_vduph((c7x_vduph_fields){
                              .dst_vbf = dst_vbf,
                              .src_bank_code = src_bank_code,
                              .src_num = src.num & 0xFu,
                              .unit_s = unit_s,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
