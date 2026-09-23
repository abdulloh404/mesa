/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWAXFER encoder.

#include "hwaxfer.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWAXFER(thames_unit unit, uint32_t xfer_src, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L1) {
      return THAMES_ENCODING_FAIL();
   }
   if (xfer_src > C7X_MMA_XFER_SRC_LAST) {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_hwaxfer((c7x_hwaxfer_fields){
                              .xfer_src = xfer_src,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}