/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWACLOSE - Close MMA

#include "hwaclose.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWACLOSE(thames_unit unit, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_S1) {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_hwaclose((c7x_hwaclose_fields){
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
