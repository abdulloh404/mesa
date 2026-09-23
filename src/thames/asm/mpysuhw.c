/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// subop = 0x1C (M-unit), dst_field = 0x12

#include "mpysuhw.h"
#include "c7x_encoder.h"

thames_encoded
asm_MPYSUHW(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t src2_bank = src2_r.bank, src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   uint32_t dst_is_long;
   uint32_t pred, op3_low2, shadow;
   uint32_t src1_field, src2_field;
   uint32_t op1_bank_bit, side;

   op3_low2 = dst_num & 0x3u;
   src2_field = src2_num;

   switch (unit) {
   case THAMES_UNIT_M1:
      if (!(src1_bank == BANK_A || src1_bank == BANK_AL || src1_bank == BANK_AM))
         return THAMES_ENCODING_FAIL();
      dst_is_long = (dst_bank == BANK_AL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_AM) ? 1u : 0u;
      pred =
         ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | (((dst_bank == BANK_AL || dst_bank == BANK_AM) ? 1u : 0u) << 3);
      src1_field = src1_num;
      op1_bank_bit = (src1_bank == BANK_AM) ? 1u : 0u;
      side = 0u;
      break;

   case THAMES_UNIT_M2:
      if (!(src1_bank == BANK_B || src1_bank == BANK_BL || src1_bank == BANK_BM))
         return THAMES_ENCODING_FAIL();
      dst_is_long = (dst_bank == BANK_BL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_BM) ? 1u : 0u;
      pred =
         ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | (((dst_bank == BANK_BL || dst_bank == BANK_BM) ? 1u : 0u) << 3);
      src1_field = src1_num;
      op1_bank_bit = (src1_bank == BANK_BM) ? 1u : 0u;
      side = 1u;
      break;

   default:
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_mpyww((c7x_mpyww_fields){
                              .pred = pred,
                              .op3_low2 = op3_low2,
                              .src1_shadow = shadow,
                              .src2 = src2_field,
                              .op1_bank_bit = op1_bank_bit,
                              .src1 = src1_field,
                              .subop = 0x1Cu,
                              .dst = 0x12u,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
