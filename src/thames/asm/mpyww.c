/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// MPYWW encoder.

#include "mpyww.h"
#include "c7x_encoder.h"

thames_encoded
asm_MPYWW(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t src2_bank = src2_r.bank, src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   /*
    * Encoding pattern:
    *
    *   pred[0]  = dst_num[2]
    *   pred[1]  = dst_num[3]
    *   pred[2]  = dst is Long bank (AL / BL)
    *   pred[3]  = unit-specific (see below)
    *   op3_low2 = dst_num[1:0]
    *   shadow   = src2 is Managed bank (AM / BM)
    *   src1     = src1_num[3:0]  (+ bit4 = src1_is_base for X-units)
    *   src2     = src2_num[3:0]
    *   dst      = unit-specific constant or bank test
    */

   uint32_t dst_is_base = 0, dst_is_long;
   uint32_t pred, op3_low2, shadow;
   uint32_t src1_field, src2_field, dst_field;
   uint32_t op1_bank_bit, side, subop;

   /* Fields common to all units */
   op3_low2 = dst_num & 0x3u;
   src2_field = src2_num;

   switch (unit) {
   case THAMES_UNIT_N1:
      if (!(src1_bank == BANK_A || src1_bank == BANK_AM))
         return THAMES_ENCODING_FAIL();
      dst_is_long = (dst_bank == BANK_AL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_AM) ? 1u : 0u;
      pred =
         ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | (((dst_bank == BANK_AL || dst_bank == BANK_AM) ? 1u : 0u) << 3);
      src1_field = src1_num;
      dst_field = 2u;
      op1_bank_bit = (src1_bank == BANK_AM) ? 1u : 0u;
      side = 0u;
      subop = 0x77u;
      break;

   case THAMES_UNIT_N1X:
      if (!(src1_bank == BANK_B || src1_bank == BANK_BL || src1_bank == BANK_BM))
         return THAMES_ENCODING_FAIL();
      dst_is_base = (dst_bank == BANK_A || dst_bank == BANK_D) ? 1u : 0u;
      dst_is_long = (dst_bank == BANK_AL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_AM) ? 1u : 0u;
      {
         uint32_t src1_is_B = (src1_bank == BANK_B) ? 1u : 0u;
         pred = ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | ((src1_is_B ^ dst_is_base) << 3);
         src1_field = src1_num | (src1_is_B << 4);
         dst_field = src1_is_B ? 2u : 0u;
      }
      op1_bank_bit = 0u;
      side = 0u;
      subop = 0x77u;
      break;

   case THAMES_UNIT_N2:
      if (!(src1_bank == BANK_B || src1_bank == BANK_BM))
         return THAMES_ENCODING_FAIL();
      dst_is_long = (dst_bank == BANK_BL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_BM) ? 1u : 0u;
      pred =
         ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | (((dst_bank == BANK_BL || dst_bank == BANK_BM) ? 1u : 0u) << 3);
      src1_field = src1_num;
      dst_field = 2u;
      op1_bank_bit = (src1_bank == BANK_BM) ? 1u : 0u;
      side = 1u;
      subop = 0x77u;
      break;

   case THAMES_UNIT_N2X:
      if (!(src1_bank == BANK_A || src1_bank == BANK_AL || src1_bank == BANK_AM))
         return THAMES_ENCODING_FAIL();
      dst_is_base = (dst_bank == BANK_B || dst_bank == BANK_D) ? 1u : 0u;
      dst_is_long = (dst_bank == BANK_BL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_BM) ? 1u : 0u;
      {
         uint32_t src1_is_A = (src1_bank == BANK_A) ? 1u : 0u;
         pred = ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | ((src1_is_A ^ dst_is_base) << 3);
         src1_field = src1_num | (src1_is_A << 4);
         dst_field = src1_is_A ? 2u : 0u;
         side = src1_is_A;
      }
      op1_bank_bit = 0u;
      subop = 0x77u;
      break;

   case THAMES_UNIT_M1:
      if (!(src1_bank == BANK_A || src1_bank == BANK_AL || src1_bank == BANK_AM))
         return THAMES_ENCODING_FAIL();
      dst_is_long = (dst_bank == BANK_AL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_AM) ? 1u : 0u;
      pred =
         ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | (((dst_bank == BANK_AL || dst_bank == BANK_AM) ? 1u : 0u) << 3);
      src1_field = src1_num;
      dst_field = 0x0Au;
      op1_bank_bit = (src1_bank == BANK_AM) ? 1u : 0u;
      side = 0u;
      subop = 0x32u;
      break;

   case THAMES_UNIT_M2:
      if (!(src1_bank == BANK_B || src1_bank == BANK_BL || src1_bank == BANK_BM))
         return THAMES_ENCODING_FAIL();
      dst_is_long = (dst_bank == BANK_BL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_BM) ? 1u : 0u;
      pred =
         ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | (((dst_bank == BANK_BL || dst_bank == BANK_BM) ? 1u : 0u) << 3);
      src1_field = src1_num;
      dst_field = 0x0Au;
      op1_bank_bit = (src1_bank == BANK_BM) ? 1u : 0u;
      side = 1u;
      subop = 0x32u;
      break;

   case THAMES_UNIT_M2X:
      if (!(src1_bank == BANK_A || src1_bank == BANK_AL || src1_bank == BANK_AM))
         return THAMES_ENCODING_FAIL();
      dst_is_base = (dst_bank == BANK_B || dst_bank == BANK_D) ? 1u : 0u;
      dst_is_long = (dst_bank == BANK_BL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_BM) ? 1u : 0u;
      {
         uint32_t src1_is_A = (src1_bank == BANK_A) ? 1u : 0u;
         pred = ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | ((src1_is_A ^ dst_is_base) << 3);
         src1_field = src1_num | (src1_is_A << 4);
      }
      dst_field = 0x0Au;
      op1_bank_bit = 0u;
      side = 1u;
      subop = 0x32u;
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
                              .subop = subop,
                              .dst = dst_field,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}