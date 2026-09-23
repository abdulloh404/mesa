/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VINTSP .L2 src, dst
//   src: VBL register (VBL_n → src_field = 0x20+n)
//         or SE0++ (BANK_SE, num=2 → src_field = 0x3E)
//   dst: VB/VBL/VBM register; vb_field: VBM→0x20+n, VBL→0x30+n, VB→n
//
// word = (vb(dst) << 26) | (src_field << 14) | 0x02100022 | pc

#include "vintsp.h"
#include "c7x_encoder.h"

static uint32_t
vintsp_vbf(thames_reg r)
{
   switch (r.bank) {
   case BANK_VBM:
      return 0x20u + r.num;
   case BANK_VBL:
      return 0x30u + r.num;
   default:
      return r.num; /* BANK_VB */
   }
}

thames_encoded
asm_VINTSP(thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   uint32_t src_field;
   if (src.bank == BANK_SE)
      src_field = 0x3eu + (src.num & 1u);
   else
      src_field = 0x20u + src.num; /* VBL_n -> 0x20+n */

   return (thames_encoded){
      c7x_encode_vintsp(
         (c7x_vintsp_fields){.dst = vintsp_vbf(dst), .src_field = src_field, .packet_continue = packet_continue}),
      0, 0, 0};
}
