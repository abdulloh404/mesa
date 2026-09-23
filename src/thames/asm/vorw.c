/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VORW encoder: .L1/.L2/.S1/.S2/.M1/.M2 and the .M1X cross path.

#include "vorw.h"
#include "asm_types.h"
#include "c7x_encoder.h"

/* 1 for "special" (non-standard) register banks. */
static uint32_t
vorw_is_special(uint32_t bank)
{
   return c7x_bank_is_long(bank) || c7x_bank_is_mid(bank);
}

/* Unit selector: L→0, S→1, M→2 */
static uint32_t
vorw_unit_select(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      return 0u;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      return 1u;
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M1X:
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
      return 2u;
   default:
      return 0u;
   }
}

/* Side: 0 for side-1 units, 1 for side-2 */
static uint32_t
vorw_side(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
      return 1u;
   default:
      return 0u;
   }
}

/* Cross-path flag */
static uint32_t
vorw_is_cross(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1X:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S1X:
   case THAMES_UNIT_S2X:
   case THAMES_UNIT_M1X:
   case THAMES_UNIT_M2X:
      return 1u;
   default:
      return 0u;
   }
}

thames_encoded
asm_VORW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t top4 = c7x_bank_hi_wide(dst);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t fieldA = ((dst.num & 3u) << 4) | (vorw_is_special(src2.bank) << 3) | (src2.num >> 2);

   uint32_t fieldB =
      ((src2.num & 3u) << 4) | (vorw_is_special(src1.bank) << 3) | (vorw_is_cross(unit) << 2) | (src1.num >> 2);

   uint32_t fieldC = ((src1.num & 3u) << 4) | 1u;

   return (thames_encoded){c7x_encode_vorw((c7x_vorw_fields){
                              .unknown_top4 = top4,
                              .fieldA = fieldA,
                              .fieldB = fieldB,
                              .fieldC = fieldC,
                              .unit_select = vorw_unit_select(unit),
                              .side = vorw_side(unit),
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
