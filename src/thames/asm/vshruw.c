/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VSHRUW encoder.
//
// Units: .L1, .L2, .S1, .S2
// Field formulas (VSHRUW .{L,S}{1,2} src1,src2,dst):
//   unknown_top4  = (dst.num >> 2) | (is_xM(dst) << 3) | (is_D(dst) << 2)
//   fieldA        = (src2.num >> 2) | (is_xL(src2) << 3) | ((dst.num & 3) << 4)
//   fieldB        = (src1.num >> 2)  | (is_xL(src1) << 3)  | ((src2.num & 3) << 4)
//   fieldC        = 5 | ((src1.num & 3) << 4)
//   unit_select   = 0 for L, 1 for S
//   side          = 0 for side1, 1 for side2

#include "vshruw.h"
#include "c7x_encoder.h"

/* The source fields are a bit short and carry only the long-bank flag:
 * an M-file or D-bank source is indistinguishable from its base twin here,
 * which is why this is not the shared narrow nibble. */
static uint32_t
reg_hi2(thames_reg r)
{
   return (r.num >> 2) | (c7x_bank_is_long(r.bank) << 3);
}

thames_encoded
asm_VSHRUW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t unit_sel, side;

   switch (unit) {
   case THAMES_UNIT_L1:
      unit_sel = 0u;
      side = 0u;
      break;
   case THAMES_UNIT_L1X:
      unit_sel = 0u;
      side = 0u;
      break;
   case THAMES_UNIT_L2:
      unit_sel = 0u;
      side = 1u;
      break;
   case THAMES_UNIT_S1:
      unit_sel = 1u;
      side = 0u;
      break;
   case THAMES_UNIT_S2:
      unit_sel = 1u;
      side = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   /* Cross-path: src1 bank flag goes to bit[2] instead of is_long at bit[3] */
   uint32_t fB;
   if (unit == THAMES_UNIT_L1X) {
      uint32_t is_base_src1 = (src1.bank == BANK_B) ? 1u : 0u;
      fB = (src1.num >> 2) | (is_base_src1 << 2) | ((src2.num & 3u) << 4);
   } else {
      fB = reg_hi2(src1) | ((src2.num & 3u) << 4);
   }

   uint32_t hi_dst = c7x_bank_hi_wide(dst);
   if (hi_dst == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vshruw((c7x_vshruw_fields){
                              .unknown_top4 = hi_dst,
                              .fieldA = reg_hi2(src2) | ((dst.num & 3u) << 4),
                              .fieldB = fB,
                              .fieldC = 5u | ((src1.num & 3u) << 4),
                              .unit_select = unit_sel,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
