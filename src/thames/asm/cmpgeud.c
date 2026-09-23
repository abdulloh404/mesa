/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Identical to CMPGED except fixed_8=1 (unsigned comparison).

#include "cmpgeud.h"
#include "c7x_encoder.h"
#include "cmp_common.h"

thames_encoded
asm_CMPGEUD(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t src2_bank = src2_r.bank, src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t side, is_cross;
   uint32_t op_mode;

   switch (unit) {
   case THAMES_UNIT_L1:
      op_mode = 0x10u;
      side = 0u;
      is_cross = 0u;
      break;
   case THAMES_UNIT_L1X:
      op_mode = 0x10u;
      side = 0u;
      is_cross = 1u;
      break;
   case THAMES_UNIT_L2:
      op_mode = 0x10u;
      side = 1u;
      is_cross = 0u;
      break;
   case THAMES_UNIT_L2X:
      op_mode = 0x10u;
      side = 1u;
      is_cross = 1u;
      break;
   case THAMES_UNIT_S1:
      op_mode = 0x11u;
      side = 0u;
      is_cross = 0u;
      break;
   case THAMES_UNIT_S1X:
      op_mode = 0x11u;
      side = 0u;
      is_cross = 1u;
      break;
   case THAMES_UNIT_S2:
      op_mode = 0x11u;
      side = 1u;
      is_cross = 0u;
      break;
   case THAMES_UNIT_S2X:
      op_mode = 0x11u;
      side = 1u;
      is_cross = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   /* Bank validation: side 0 = A-side, side 1 = B-side */
   if (side == 0u) {
      if (is_cross) {
         if (!(src1_bank == BANK_B || src1_bank == BANK_BL))
            return THAMES_ENCODING_FAIL();
         if (!(src2_bank == BANK_A || src2_bank == BANK_AL))
            return THAMES_ENCODING_FAIL();
      } else {
         if (!(src1_bank == BANK_A || src1_bank == BANK_AL))
            return THAMES_ENCODING_FAIL();
         if (!(src2_bank == BANK_A || src2_bank == BANK_AL))
            return THAMES_ENCODING_FAIL();
      }
      if (!(dst_bank == BANK_A || dst_bank == BANK_AL || dst_bank == BANK_AM || dst_bank == BANK_D))
         return THAMES_ENCODING_FAIL();
   } else {
      if (is_cross) {
         if (!(src1_bank == BANK_A || src1_bank == BANK_AL))
            return THAMES_ENCODING_FAIL();
         if (!(src2_bank == BANK_B || src2_bank == BANK_BL))
            return THAMES_ENCODING_FAIL();
      } else {
         if (!(src1_bank == BANK_B || src1_bank == BANK_BL))
            return THAMES_ENCODING_FAIL();
         if (!(src2_bank == BANK_B || src2_bank == BANK_BL))
            return THAMES_ENCODING_FAIL();
      }
      if (!(dst_bank == BANK_B || dst_bank == BANK_BL || dst_bank == BANK_BM))
         return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_cmpged((c7x_cmpged_fields){
                              .dst_hi = cmp_dst_hi(dst_bank),
                              .dst = cmp_dst_field(dst_bank, dst_num),
                              .src2 = src2_num,
                              .src1_long = (src1_bank == BANK_AL || src1_bank == BANK_BL) ? 1u : 0u,
                              .src1_enc = (src1_num << 1) | 0x1u,
                              .fixed_12 = 0u,
                              .flag25 = (src2_bank == BANK_AL || src2_bank == BANK_BL) ? 1u : 0u,
                              .cross = is_cross,
                              .fixed_11 = 1u,
                              .fixed_10 = 1u,
                              .cross2 = (op_mode & 0x1u) ? 0u : 1u, /* S-unit: 0, L-unit: 1 */
                              .fixed_8 = 1u,                        /* unsigned: always 1 */
                              .op_mode = op_mode,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
