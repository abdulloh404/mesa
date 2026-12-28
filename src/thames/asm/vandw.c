/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

//
// L1/L2: vector encoding via c7x_encode_vandw layout (parameterised side).
// M1/M1X: scalar encoding via c7x_encode_mpyww (subop=0xF, dst=0x1A).

#include "vandw.h"
#include "c7x_encoder.h"

/* --------------- L-unit (vector) helpers --------------- */

static thames_encoded
vandw_vector(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t unit_code;
   switch (unit) {
   case THAMES_UNIT_L1:
      unit_code = 0u;
      break;
   case THAMES_UNIT_L2:
      unit_code = 1u;
      break;
   case THAMES_UNIT_S1:
      unit_code = 2u;
      break;
   case THAMES_UNIT_S2:
      unit_code = 3u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t top4 = c7x_vec_bank_hi(dst);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   /* Build manually to parameterise the unit code. */
   uint32_t v = 0x000003e0u; /* base WITHOUT unit bits */
   v |= (unit_code << 1);
   v |= (packet_continue ? 1u : 0u);
   v |= (top4 << 28);
   v |= ((((dst.num & 3u) << 4) | (((src2.bank == BANK_VBL || src2.bank == BANK_VBM) ? 1u : 0u) << 3) | (src2.num >> 2))
         << 22);
   v |=
      ((((src2.num & 3u) << 4) | (((src1.bank == BANK_VBL || src1.bank == BANK_VBM) ? 1u : 0u) << 3) | (src1.num >> 2))
       << 16);
   v |= ((((src1.num & 3u) << 4) | 0x01u) << 10);

   return (thames_encoded){v, 0};
}

static thames_encoded
vandw_scalar_vector(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t unit_code;
   switch (unit) {
   case THAMES_UNIT_L1:
      unit_code = 0u;
      break;
   case THAMES_UNIT_L2:
      unit_code = 1u;
      break;
   case THAMES_UNIT_S1:
      unit_code = 2u;
      break;
   case THAMES_UNIT_S2:
      unit_code = 3u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t hi_dst = c7x_bank_hi_wide(dst);
   uint32_t hi_src2 = c7x_bank_hi_narrow(src2);
   uint32_t hi_src1 = c7x_bank_hi_narrow(src1);
   if (hi_dst == C7X_BANK_HI_INVALID || hi_src2 == C7X_BANK_HI_INVALID || hi_src1 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t v = 0x000003e0u;
   v |= (unit_code << 1);
   v |= (packet_continue ? 1u : 0u);
   v |= (hi_dst << 28);
   v |= ((((dst.num & 3u) << 4) | hi_src2) << 22);
   v |= ((((src2.num & 3u) << 4) | hi_src1) << 16);
   v |= ((((src1.num & 3u) << 4) | 0x01u) << 10);

   return (thames_encoded){v, 0};
}

/* --------------- M-unit (scalar) encoding --------------- */

static thames_encoded
vandw_m(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t src1_bank = src1.bank, src1_num = src1.num;
   uint32_t src2_bank = src2.bank, src2_num = src2.num;
   uint32_t dst_bank = dst.bank, dst_num = dst.num;

   uint32_t dst_is_long, dst_is_base = 0;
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

   case THAMES_UNIT_M1X:
      if (!(src1_bank == BANK_A || src1_bank == BANK_AL || src1_bank == BANK_AM || src1_bank == BANK_B ||
            src1_bank == BANK_BL || src1_bank == BANK_BM))
         return THAMES_ENCODING_FAIL();
      dst_is_base = (dst_bank == BANK_A || dst_bank == BANK_D) ? 1u : 0u;
      dst_is_long = (dst_bank == BANK_AL || dst_bank == BANK_D) ? 1u : 0u;
      shadow = (src2_bank == BANK_AM) ? 1u : 0u;
      {
         uint32_t src1_is_B = (src1_bank == BANK_B) ? 1u : 0u;
         pred = ((dst_num >> 2) & 0x3u) | (dst_is_long << 2) | ((src1_is_B ^ dst_is_base) << 3);
         src1_field = src1_num | (src1_is_B << 4);
      }
      op1_bank_bit = 0u;
      side = 0u;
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
                              .subop = 0x0Fu,
                              .dst = 0x1Au,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

/* --------------- Top-level dispatch --------------- */

thames_encoded
asm_VANDW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L2:
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S2:
      if (c7x_bank_is_vector(src1.bank))
         return vandw_vector(unit, src1, src2, dst, packet_continue);
      return vandw_scalar_vector(unit, src1, src2, dst, packet_continue);
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M1X:
      return vandw_m(unit, src1, src2, dst, packet_continue);
   default:
      return THAMES_ENCODING_FAIL();
   }
}
