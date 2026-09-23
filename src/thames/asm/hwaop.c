/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWAOP - MMA Operation with Source Select

#include "hwaop.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWAOP(thames_unit unit, uint32_t a_source_select, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_S1) {
      return THAMES_ENCODING_FAIL();
   }
   if (a_source_select > C7X_MMA_A_SOURCE_SELECT_LAST) {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_hwaop((c7x_hwaop_fields){
                              .a_source_select = a_source_select,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
