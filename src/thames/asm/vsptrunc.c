/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VSPTRUNC .L2 src, dst
//   src: VBL register (encoded at bits[19:14] = 0x20 + VBL_src_num)
//   dst: VBL register (encoded at bits[31:26] = 0x30 + VBL_dst_num)
//
// word = ((0x30 + VBL_dst) << 26) | ((0x20 + VBL_src) << 14) | 0x022000e2 | pc

#include "vsptrunc.h"
#include "c7x_encoder.h"

thames_encoded
asm_VSPTRUNC(thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   if (src.bank != BANK_VBL || dst.bank != BANK_VBL)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vsptrunc((c7x_vsptrunc_fields){.dst_vbl = 0x30u + (dst.num & 0xFu),
                                                                     .src_vbl = 0x20u + (src.num & 0xFu),
                                                                     .packet_continue = packet_continue}),
                           0, 0, 0};
}
