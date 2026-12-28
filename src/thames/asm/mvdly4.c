/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Reuses c7x_encode_mv() layout. Differs from MV only in operand_low6
// (and operand_mid6 for N units).

#include "mvdly4.h"
#include "c7x_encoder.h"

thames_encoded
asm_MVDLY4(thames_unit unit, thames_reg src_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;
   uint32_t dst_num = dst_r.num;

   uint32_t unit_code;
   uint32_t is_n_unit = 0u;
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
   case THAMES_UNIT_M1:
      unit_code = 4u;
      break;
   case THAMES_UNIT_M2:
      unit_code = 5u;
      break;
   case THAMES_UNIT_N1:
      unit_code = 4u;
      is_n_unit = 1u;
      break;
   case THAMES_UNIT_N2:
      unit_code = 5u;
      is_n_unit = 1u;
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

   uint32_t mid6, low6;
   if (is_n_unit) {
      /* N units: mid6 bottom nibble = 0x08 (vs 0x02 for L/S/M), low6 = 0x10 */
      mid6 = (((src_index % 4u) << 4) | 0x08u) & 0x3Fu;
      low6 = 0x10u;
   } else if (unit_code <= 3u) {
      /* L/S units: low6 = 0x0C */
      mid6 = (((src_index % 4u) << 4) | 0x02u) & 0x3Fu;
      low6 = 0x0Cu;
   } else {
      /* M units: low6 = 0x04 */
      mid6 = (((src_index % 4u) << 4) | 0x02u) & 0x3Fu;
      low6 = 0x04u;
   }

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
