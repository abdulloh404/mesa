/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

//
// Instruction:  VPACKP2 .S[12][X] src1, src2, dst
//
// Four forms distinguished by src1 register bank:
//   .S2  VBL/VB src1, VBL/VB src2, VBL/VB dst  – vector-to-vector
//   .S2X A src1 (cross-path), VBL/VB src2, VBL/VB dst
//   .S1  AL src1, AL src2, AL/VBL dst           – scalar-to-scalar
//   .S1X B src1 (cross-path), AL src2, AL dst
//
// Encoding:
//   b31:26 = dst_field:   VB→num, VBL/AL→0x30+num
//   b25:22 = src2_hi:     VBL/AL: 8+(num>>2);   VB: 1+(num>>3)
//   b21:18 = src2_lo:     (num&3)<<2 | src1_type_bits, where
//              src1_type_bits = 2 if src1 is VBL/AL bank
//              src1_type_bits = 1 if src1 is A/B scalar (cross-path)
//              src1_type_bits = 0 if src1 is VB bank
//   b17:14 = src1.num (any bank)
//   b13:8  = 0x2a
//   b7:0   = 0x64|pc (S1/S1X)  or  0x66|pc (S2/S2X)
//
// s1_form (S1/S1X) is inferred from src1.bank:
//   BANK_AL or BANK_B → S1/S1X → base7=0x64
//   other             → S2/S2X → base7=0x66

#include "vpackp2.h"
#include "c7x_encoder.h"

thames_encoded
asm_VPACKP2(thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   int s1_form = (src1.bank == BANK_AL || src1.bank == BANK_B);

   /* src1_type_bits: encodes the src1 register kind into b21:18 bits [1:0] */
   uint32_t src1_type;
   if (src1.bank == BANK_A || src1.bank == BANK_B)
      src1_type = 1u; /* cross-path scalars */
   else if (src1.bank == BANK_VB)
      src1_type = 0u; /* VB full-vector */
   else
      src1_type = 2u; /* VBL/AL same-side */

   /* b31:26 – dst */
   uint32_t dst_f = (dst.bank == BANK_VB) ? dst.num : (0x30u + dst.num);

   /* b25:22 – src2 high part */
   uint32_t src2_hi = (src2.bank == BANK_VB) ? (1u + (src2.num >> 3)) : (8u + (src2.num >> 2));

   /* b21:18 – src2 low part */
   uint32_t src2_lo = ((src2.num & 3u) << 2) | src1_type;

   return (thames_encoded){c7x_encode_vpackp2((c7x_vpackp2_fields){
                              .dst_vbf = dst_f,
                              .src2_hi = src2_hi,
                              .src2_lo = src2_lo,
                              .src1_num = src1.num,
                              .is_s2 = s1_form ? 0u : 1u,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
