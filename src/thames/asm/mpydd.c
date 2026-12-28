/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// MPYDD encoder.

#include "mpydd.h"
#include "c7x_encoder.h"

thames_encoded
asm_MPYDD(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t p_bit)
{
   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t src2_bank = src2_r.bank, src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   /*
    * MPYDD is N-unit only.  Same cross-path pattern as MPYWW N-units:
    *   shadow   = src2 is Managed bank (AM / BM)
    *   pred     = (dst_num >> 2) & 3    (upper bits 0 for double-reg range)
    *   op3_low2 = dst_num & 3           (bit 0 = 0 for even-only regs)
    *   dst      = cross ? 0xA : 0       (vs MPYWW's cross ? 2 : 0)
    *   src1     = src1_num  (+ bit4 = src1_is_base for X-units)
    *   src2     = src2_num
    */

   uint32_t shadow;
   uint32_t src1_field, dst_field;
   uint32_t op1_bank_bit, side;

   switch (unit) {
   case THAMES_UNIT_N1:
      if (!(src1_bank == BANK_A || src1_bank == BANK_AM))
         return THAMES_ENCODING_FAIL();
      shadow = (src2_bank == BANK_AM) ? 1u : 0u;
      src1_field = src1_num;
      dst_field = 0xAu;
      op1_bank_bit = (src1_bank == BANK_AM) ? 1u : 0u;
      side = 0u;
      break;

   case THAMES_UNIT_N1X:
      if (!(src1_bank == BANK_B || src1_bank == BANK_BL || src1_bank == BANK_BM))
         return THAMES_ENCODING_FAIL();
      shadow = (src2_bank == BANK_AM) ? 1u : 0u;
      {
         uint32_t src1_is_B = (src1_bank == BANK_B) ? 1u : 0u;
         src1_field = src1_num | (src1_is_B << 4);
         dst_field = src1_is_B ? 0xAu : 0u;
      }
      op1_bank_bit = 0u;
      side = 0u;
      break;

   case THAMES_UNIT_N2:
      if (!(src1_bank == BANK_B || src1_bank == BANK_BM))
         return THAMES_ENCODING_FAIL();
      shadow = (src2_bank == BANK_BM) ? 1u : 0u;
      src1_field = src1_num;
      dst_field = 0xAu;
      op1_bank_bit = (src1_bank == BANK_BM) ? 1u : 0u;
      side = 1u;
      break;

   case THAMES_UNIT_N2X:
      if (!(src1_bank == BANK_A || src1_bank == BANK_AL || src1_bank == BANK_AM))
         return THAMES_ENCODING_FAIL();
      shadow = (src2_bank == BANK_BM) ? 1u : 0u;
      {
         uint32_t src1_is_A = (src1_bank == BANK_A) ? 1u : 0u;
         src1_field = src1_num | (src1_is_A << 4);
         dst_field = src1_is_A ? 0xAu : 0u;
         side = src1_is_A;
      }
      op1_bank_bit = 0u;
      break;

   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t pred = (dst_num >> 2) & 0x3u;
   /* Managed-bank dst sets pred bit 3, D-bank sets pred bit 2,
    * Long-bank (AL/BL) sets both bits 3:2 */
   if (dst_bank == BANK_AM || dst_bank == BANK_BM)
      pred |= 0x8u;
   else if (dst_bank == BANK_AL || dst_bank == BANK_BL)
      pred |= 0xCu;
   else if (dst_bank == BANK_D)
      pred |= 0x4u;
   uint32_t op3_low2 = dst_num & 0x3u;

   return (thames_encoded){c7x_encode_mpydd((c7x_mpydd_fields){
                              .pred = pred,
                              .op3_low2 = op3_low2,
                              .src1_shadow = shadow,
                              .src2 = src2_num,
                              .op1_bank_bit = op1_bank_bit,
                              .src1 = src1_field,
                              .dst = dst_field,
                              .side = side,
                              .packet_continue = p_bit ? 1u : 0u,
                           }),
                           0};
}
