/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/vmv.py.

#include "vmv.h"
#include "c7x_encoder.h"

thames_encoded
asm_VMV(thames_unit unit, thames_reg src_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;
   uint32_t dst_num = dst_r.num;

   /* The column-flow execs also move on .M2 and .C2.  The operand fields sit
    * where they do on .L2/.S2; the unit code changes, and .C2 carries a mid6
    * low nibble of 0x4 instead of 0x2. */
   uint32_t unit_code;
   uint32_t mid6_low = 0x2u;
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
   case THAMES_UNIT_M2:
      unit_code = 5u;
      break;
   case THAMES_UNIT_C2:
      unit_code = 7u;
      mid6_low = 0x4u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t src_index;
   if (src_bank == BANK_SE) {
      /* SE0/SE1 (no-adv) → 60/61, SE0++/SE1++ → 62/63 (num=0..3 → 60+num);
       * the streaming engine is a side-1 source. */
      if (thames_unit_side(unit) != 1)
         return THAMES_ENCODING_FAIL();
      src_index = src_num + 60u;
   } else if (src_bank == BANK_VB) {
      src_index = src_num;
   } else if (src_bank == thames_unit_alt_vec_bank(unit)) {
      /* the unit's second vector file: VBL on .L2/.S2, VBM on .M2/.C2 */
      src_index = src_num + 32u;
   } else {
      return THAMES_ENCODING_FAIL();
   }
   uint32_t b17_12 = (src_index / 4u) & 0x3Fu;
   uint32_t b11_6 = (((src_index % 4u) << 4) | mid6_low) & 0x3Fu;

   uint32_t low6 = 0x02u;
   uint32_t mid6 = b11_6;
   uint32_t high6 = b17_12;
   uint32_t opcode = 0x04u + ((dst_num & 0x3u) << 4);
   uint32_t top4 = c7x_vec_bank_hi(dst_r);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vmv((c7x_vmv_fields){
                              .unknown_top4 = top4,
                              .opcode = opcode,
                              .operand_low6 = low6,
                              .operand_mid6 = mid6,
                              .operand_high6 = high6,
                              .unit = unit_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

/* VMV carries its predicate inline, like MV: no CCEXT word, the condition
 * in bits[21:20] (code = pred + 1, negate in bit20). */
thames_encoded
asm_VMV_P(thames_unit unit, thames_reg src_r, thames_reg dst_r, thames_pred pred, uint32_t packet_continue)
{
   thames_encoded r = asm_VMV(unit, src_r, dst_r, packet_continue);
   if (pred.bank != BANK_A)
      return THAMES_ENCODING_FAIL();
   uint32_t code = pred.num + 1u;
   if (code > 0x7u)
      return THAMES_ENCODING_FAIL();
   r.word = (r.word & ~((0x7u << 21) | (1u << 20))) | (code << 21) | ((pred.neg & 0x1u) << 20);
   return r;
}
