/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Register and SE0++ forms.

#include "vshrm1b.h"
#include "c7x_encoder.h"

static int32_t
src_flat_index(thames_reg src)
{
   switch (src.bank) {
   case BANK_VB:
      return (int32_t)src.num;
   case BANK_VBM:
      return (int32_t)(32u + src.num);
   case BANK_VBL:
      return (int32_t)(32u + src.num);
   case BANK_SE:
      if (src.num <= 3u) {
         // SE0/SE1 (no-adv) → 60/61, SE0++/SE1++ → 62/63 (num=0..3 → 60+num).
         return (int32_t)(60u + src.num);
      }
      return -1;
   default:
      return -1;
   }
}

static int32_t
shift_hi2(thames_reg shift)
{
   switch (shift.bank) {
   case BANK_A:
   case BANK_B:
   case BANK_D:
      return (int32_t)(shift.num >> 2);
   case BANK_AL:
   case BANK_BL:
   case BANK_AM:
   case BANK_BM:
      /* A shift from the L or M sub-bank sets the hi-bank bit; the two are
       * mutually exclusive per unit (BL on .L2/.S2, BM on .C2). */
      return (int32_t)((shift.num >> 2) | (1u << 3));
   default:
      return -1;
   }
}

thames_encoded
thames_vshrm_encode(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t stride,
                    uint32_t packet_continue)
{
   uint32_t unit_sel;
   uint32_t side;
   int32_t src_flat = src_flat_index(src);
   int32_t sh_hi = shift_hi2(shift);

   if (src_flat < 0 || sh_hi < 0)
      return THAMES_ENCODING_FAIL();

   uint32_t hi_dst = c7x_vec_bank_hi(dst);
   if (hi_dst == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   /* Sub-bank rule: the L/S side reaches the VBL source and BL shift, the C
    * side reaches VBM and BM.  Reject the other sub-bank so a caller cannot
    * spell a form the unit has no encoding for. */
   uint32_t valt = thames_unit_alt_vec_bank(unit);
   if ((src.bank == BANK_VBL || src.bank == BANK_VBM) && src.bank != valt)
      return THAMES_ENCODING_FAIL();
   uint32_t balt = (valt == BANK_VBM) ? BANK_BM : BANK_BL;
   if ((shift.bank == BANK_BL || shift.bank == BANK_BM) && shift.bank != balt)
      return THAMES_ENCODING_FAIL();

   uint32_t fieldA = (uint32_t)sh_hi | ((dst.num & 3u) << 4);
   uint32_t fieldB = ((uint32_t)src_flat >> 2) | ((shift.num & 3u) << 4);

   /* .C2 carries a distinct unit/opcode low half and fieldC nibble (0x2b2e
    * against .L2/.S2's 0x3f0x); the operand fields sit at the same bit
    * positions, so build the word on the .C2 base. */
   if (unit == THAMES_UNIT_C2) {
      return (thames_encoded){0x00002b2eu | (hi_dst << 28) | (fieldA << 22) | (fieldB << 16) |
                                 (((uint32_t)src_flat & 3u) << 14) | ((stride & 3u) << 6) | (packet_continue ? 1u : 0u),
                              0};
   }

   switch (unit) {
   case THAMES_UNIT_L2:
      unit_sel = 0u;
      side = 1u;
      break;
   case THAMES_UNIT_S2:
      unit_sel = 1u;
      side = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_vshrm1b((c7x_vshrm1b_fields){
                              .unknown_top4 = hi_dst,
                              .fieldA = fieldA,
                              .fieldB = fieldB,
                              .fieldC = 0xFu | (((uint32_t)src_flat & 3u) << 4),
                              .stride = stride,
                              .unit_select = unit_sel,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

thames_encoded
asm_VSHRM1B(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t packet_continue)
{
   return thames_vshrm_encode(unit, src, shift, dst, 0u, packet_continue);
}
