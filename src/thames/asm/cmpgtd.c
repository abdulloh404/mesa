/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// CMPGTD encoder.

#include "cmpgtd.h"
#include "c7x_encoder.h"
#include "cmp_common.h"

thames_encoded
asm_CMPGTD(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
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
         /* S1X: src1 from B-side, src2/dst from A-side */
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
         /* L2X/S2X: src1 from A-side, src2/dst from B-side */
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

   return (thames_encoded){c7x_encode_cmpgtd((c7x_cmpgtd_fields){
                              .dst_hi = cmp_dst_hi(dst_bank),
                              .dst = cmp_dst_field(dst_bank, dst_num),
                              .src2 = src2_num,
                              .src1_long = (src1_bank == BANK_AL || src1_bank == BANK_BL) ? 1u : 0u,
                              .src1_enc = (src1_num << 1) | 0x1u,
                              .fixed_12 = 1u,
                              .flag25 = (src2_bank == BANK_AL || src2_bank == BANK_BL) ? 1u : 0u,
                              .cross = is_cross,
                              .fixed_11 = 1u,
                              .cross2 = 0u,
                              .fixed_8 = 1u,
                              .op_mode = op_mode,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

thames_encoded
asm_CMPGTD_I(thames_unit unit, thames_reg src1_r, int32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t side, is_cross_f;
   uint32_t op_mode;

   switch (unit) {
   case THAMES_UNIT_L1:
      op_mode = 0x10u;
      side = 0u;
      is_cross_f = 0u;
      break;
   case THAMES_UNIT_L1X:
      op_mode = 0x10u;
      side = 0u;
      is_cross_f = 1u;
      break;
   case THAMES_UNIT_L2:
      op_mode = 0x10u;
      side = 1u;
      is_cross_f = 0u;
      break;
   case THAMES_UNIT_L2X:
      op_mode = 0x10u;
      side = 1u;
      is_cross_f = 1u;
      break;
   case THAMES_UNIT_S1:
      op_mode = 0x11u;
      side = 0u;
      is_cross_f = 0u;
      break;
   case THAMES_UNIT_S1X:
      op_mode = 0x11u;
      side = 0u;
      is_cross_f = 1u;
      break;
   case THAMES_UNIT_S2:
      op_mode = 0x11u;
      side = 1u;
      is_cross_f = 0u;
      break;
   case THAMES_UNIT_S2X:
      op_mode = 0x11u;
      side = 1u;
      is_cross_f = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   if (side == 0u) {
      if (is_cross_f) {
         if (!(src1_bank == BANK_B || src1_bank == BANK_BL))
            return THAMES_ENCODING_FAIL();
      } else {
         if (!(src1_bank == BANK_A || src1_bank == BANK_AL))
            return THAMES_ENCODING_FAIL();
      }
      if (!(dst_bank == BANK_A || dst_bank == BANK_AL || dst_bank == BANK_AM || dst_bank == BANK_D))
         return THAMES_ENCODING_FAIL();
   } else {
      if (is_cross_f) {
         if (!(src1_bank == BANK_A || src1_bank == BANK_AL))
            return THAMES_ENCODING_FAIL();
      } else {
         if (!(src1_bank == BANK_B || src1_bank == BANK_BL))
            return THAMES_ENCODING_FAIL();
      }
      if (!(dst_bank == BANK_B || dst_bank == BANK_BL || dst_bank == BANK_BM))
         return THAMES_ENCODING_FAIL();
   }

   uint32_t word = c7x_encode_cmpgtd((c7x_cmpgtd_fields){
      .dst_hi = cmp_dst_hi(dst_bank),
      .dst = cmp_dst_field(dst_bank, dst_num),
      .src2 = (uint32_t)(imm & 0x1f),
      .src1_long = (src1_bank == BANK_AL || src1_bank == BANK_BL) ? 1u : 0u,
      .src1_enc = (src1_num << 1) | 0x1u,
      .fixed_12 = 1u,
      .flag25 = 1u,
      .cross = is_cross_f,
      .fixed_11 = 1u,
      .cross2 = 0u,
      .fixed_8 = 1u,
      .op_mode = op_mode | 0x20u,
      .side = side,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   uint32_t cstx_val = (uint32_t)imm >> 5u;
   return thames_make_cstx(word, unit, cstx_val);
}