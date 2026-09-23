/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWAXFERH - Halfword-masked Transfer

#include "hwaxferh.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWAXFERH(thames_unit unit, uint32_t xfer_src, uint32_t psa_num, uint32_t advance, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L1) {
      return THAMES_ENCODING_FAIL();
   }
   if (xfer_src > C7X_MMA_XFER_SRC_LAST) {
      return THAMES_ENCODING_FAIL();
   }
   if (psa_num > 3) {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_hwaxferh((c7x_hwaxferh_fields){
                              .xfer_src = xfer_src,
                              .psa_num = psa_num,
                              .advance = advance ? 1u : 0u,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
