/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Format: VLLMV .L2 src1,src2,dst
// Encoding (reference-derived):
//   bits[31:26] = dst field (VB: num, VBL: 0x30+num)
//   bits[25:20] = src2.num (VB index)
//   bits[19:14] = src1.num (VB index)
//   bits[13:8]  = 0x34 (fixed)
//   bits[7:1]   = 0x61 (opcode), bit[0] = packet_continue
// Example: VLLMV .L2 VB1,VB2,VB3 = 0x0c2074c2

#include "vllmv.h"
#include "c7x_encoder.h"

thames_encoded
asm_VLLMV(uint32_t src1_num, uint32_t src2_num, uint32_t dst_bank, uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t dst_field = (dst_bank == BANK_VBL) ? (0x30u + dst_num) : dst_num;
   return (thames_encoded){c7x_encode_vllmv((c7x_vllmv_fields){.dst = dst_field & 0x3fu,
                                                               .src2 = src2_num & 0x3fu,
                                                               .src1 = src1_num & 0x3fu,
                                                               .packet_continue = packet_continue}),
                           0, 0};
}
