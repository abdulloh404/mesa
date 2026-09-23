/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWALDC - Load C Matrix

#include "hwaldc.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWALDC(thames_unit unit, uint32_t source, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L2) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t source_field = 0u;
   if (source == C7X_HWALDB_SOURCE_VBL0) {
      source_field = C7X_HWALDB_SOURCE_VBL0;
   } else if (source == C7X_HWALDB_SOURCE_SE1PP) {
      source_field = C7X_HWALDB_SOURCE_SE1PP;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_hwaldc((c7x_hwaldc_fields){
                              .source = source_field,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
