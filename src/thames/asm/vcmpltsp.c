/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VCMPLTSP .L2 src1, src2, dst_pred
//   src1: VB register (encoded at bits[19:14] = VB_num)
//   src2: VBL register (encoded at bits[23:20] = VBL_num)
//   dst:  predicate P_n (encoded as (P_num<<26) | (1<<25))
//
// word = (P_num<<26) | (1<<25) | (VBL_n<<20) | (VB_n<<14) | 0x00002122 | pc

#include "vcmpltsp.h"
#include "c7x_encoder.h"

thames_encoded
asm_VCMPLTSP(thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   if (dst.bank != BANK_PRED)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vcmpltsp((c7x_vcmpltsp_fields){.p_num = dst.num & 0x7u,
                                                                     .src2_num = src2.num & 0xFu,
                                                                     .src1_num = src1.num & 0xFu,
                                                                     .packet_continue = packet_continue}),
                           0, 0, 0};
}
