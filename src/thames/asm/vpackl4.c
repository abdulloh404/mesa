/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VPACKL4: pack lower 4 lanes of src1 and src2 into dst.
//
// Forms:
//   VPACKL4 .S2  VBx/VBLx, VBx/VBLx, VBx/VBLx   – VB/VBL operands on S2
//   VPACKL4 .S1  ALx,      ALx,       ALx           – AL operands on S1
//
// Encoding:
//   bits[31:26] = dst_vbf  (VB_n=n, VBL_n=0x30+n, AL_n=0x30+n)
//   bits[25:22] = (is_vbl_al(src2)?8:0) | (src2.num>=4?1:0)
//   bits[21:18] = ((src2.num%4)<<2) | (is_vbl_al(src1)?2:0)
//   bits[17:14] = src1.num  (4 bits)
//   bits[13:8]  = 0x29  (constant)
//   bits[7:0]   = 0xe4 | (is_S2<<1) | pc

#include "vpackl4.h"
#include <stdint.h>
#include "c7x_encoder.h"

/* VBL and AL registers share the "high" bank code in this encoding */
static inline uint32_t
_vpackl4_is_vbl_al(thames_reg r)
{
   return (r.bank == BANK_VBL || r.bank == BANK_AL) ? 1u : 0u;
}

thames_encoded
asm_VPACKL4(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   /* dst vbf: VB_n/A_n=n, VBL_n/AL_n=0x30+n */
   uint32_t dst_vbf;
   if (dst.bank == BANK_VB || dst.bank == BANK_A) {
      dst_vbf = dst.num;
   } else if (dst.bank == BANK_VBL || dst.bank == BANK_AL) {
      dst_vbf = 0x30u + dst.num;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t b25_22 = (_vpackl4_is_vbl_al(src2) ? 8u : 0u) | (src2.num >= 4u ? 1u : 0u);
   uint32_t b21_18 = ((src2.num % 4u) << 2) | (_vpackl4_is_vbl_al(src1) ? 2u : 0u);
   uint32_t b17_14 = src1.num & 0xfu;

   uint32_t is_S2 = (unit == THAMES_UNIT_S2) ? 1u : 0u;

   return (thames_encoded){c7x_encode_vpackl4((c7x_vpackl4_fields){
                              .dst_vbf = dst_vbf,
                              .src2_hi = b25_22,
                              .src2_lo = b21_18,
                              .src1_num = b17_14,
                              .is_s2 = is_S2,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
