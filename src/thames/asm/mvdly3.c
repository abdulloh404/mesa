/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// MVDLY3 — move with a 3-cycle delay.  One of the MV-family words: the
// operand layout is MVDLY4's, and only the delay count in low6 differs,
// (delay - 1) << 2 on the L and S units the column-flow execs use.

#include "mvdly3.h"
#include "c7x_encoder.h"

thames_encoded
asm_MVDLY3(thames_unit unit, thames_reg src_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;
   uint32_t dst_num = dst_r.num;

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

   uint32_t predicate = c7x_scalar_bank_hi_wide(dst_r);
   if (predicate == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t src_index = src_num;
   if (src_bank == BANK_AL || src_bank == BANK_AM || src_bank == BANK_BL || src_bank == BANK_BM)
      src_index = src_num + 32u;

   uint32_t high6 = (src_index / 4u) & 0x3Fu;
   uint32_t mid6 = (((src_index % 4u) << 4) | 0x02u) & 0x3Fu;
   uint32_t low6 = 0x08u; /* (3 - 1) << 2 */
   uint32_t opcode = 0x04u + ((dst_num & 0x3u) << 4);

   return (thames_encoded){c7x_encode_mv((c7x_mv_fields){
                              .unknown_top4 = predicate,
                              .opcode = opcode,
                              .operand_low6 = low6,
                              .operand_mid6 = mid6,
                              .operand_high6 = high6,
                              .unit = unit_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
