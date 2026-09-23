/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Packs two 32-bit scalar registers into a 64-bit paired register.
// Supported units: .L1, .L1X, .L2, .L2X
//
// Encoding (all bit fields are 0-indexed from LSB):
//   bits[31:28] = (is_BM_dst << 3) | (dst_num >> 2)
//   bits[27:22] = ((dst_num & 3) << 4) | (is_upper_s2 << 3) | (s2_num >> 2)
//   bits[21:16] = ((s2_num & 3) << 4) | (is_upper_s1 << 3) | (is_cross_s1 << 2) | (s1_num >> 2)
//   bits[15:10] = ((s1_num & 3) << 4) | 7
//   bits[9:4]   = 4  (opcode constant)
//   bits[3:1]   = unit_code  (L1/L1X=0, L2/L2X=1)
//   bits[0]     = packet_continue
//
// is_upper_s1/s2: 1 if register is BL (bank 4) or AL (bank 1)
// is_BM_dst:      1 if destination is a BM register (bank 5)
// is_cross_s1:    for L2/L2X: 1 if s1 is A/AL (cross-path);
//                 for L1/L1X: 1 if s1 is B/BL (cross-path)

#include "packw.h"
#include "asm_types.h"
#include "c7x_encoder.h"

thames_encoded
asm_PACKW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t unit_code;
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
      unit_code = 0u;
      break;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      unit_code = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t s1b = src1.bank, s1n = src1.num;
   uint32_t s2b = src2.bank, s2n = src2.num;
   uint32_t db = dst.bank, dn = dst.num;

   uint32_t is_upper_s1 = (s1b == BANK_BL || s1b == BANK_AL) ? 1u : 0u;
   uint32_t is_upper_s2 = (s2b == BANK_BL || s2b == BANK_AL) ? 1u : 0u;
   uint32_t is_BM_dst = (db == BANK_BM) ? 1u : 0u;

   /* is_cross_s1: src1 comes from the opposite side of the unit */
   uint32_t is_cross_s1;
   if (unit == THAMES_UNIT_L1 || unit == THAMES_UNIT_L1X)
      is_cross_s1 = (s1b == BANK_B || s1b == BANK_BL) ? 1u : 0u;
   else
      is_cross_s1 = (s1b == BANK_A || s1b == BANK_AL) ? 1u : 0u;

   uint32_t b31_28 = ((is_BM_dst << 3) | (dn >> 2)) & 0xFu;
   uint32_t b27_22 = (((dn & 3u) << 4) | (is_upper_s2 << 3) | (s2n >> 2)) & 0x3Fu;
   uint32_t b21_16 = (((s2n & 3u) << 4) | (is_upper_s1 << 3) | (is_cross_s1 << 2) | (s1n >> 2)) & 0x3Fu;
   uint32_t b15_10 = (((s1n & 3u) << 4) | 7u) & 0x3Fu;

   return (thames_encoded){c7x_encode_packw((c7x_packw_fields){
                              .top4 = b31_28,
                              .fieldA = b27_22,
                              .fieldB = b21_16,
                              .fieldC = b15_10,
                              .unit = unit_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0, 0};
}
