/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWALDA - Load A Matrix

#include "hwalda.h"
#include "hwaldb.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWALDA(thames_unit unit, uint32_t source, uint32_t packet_continue)
{
   uint32_t pc = packet_continue ? 1u : 0u;
   uint32_t word, num;

   /* The column-flow execs issue the A-matrix load on the .N2 unit, whose
    * only source is the streaming engine (a VBL source is an .L2-only form,
    * which has no .N2 encoding).  The unit constant is distinct from .L2's;
    * everything else about the word is fixed. */
   if (unit == THAMES_UNIT_N2) {
      if (source == C7X_HWALDB_SOURCE_SE0)
         return (thames_encoded){0x000f208au | pc, 0};
   } else if (unit != THAMES_UNIT_L2) {
      return THAMES_ENCODING_FAIL();
   }

   if (unit == THAMES_UNIT_L2 &&
       (source <= C7X_HWALDB_SOURCE_VBL7 ||
        source == C7X_HWALDB_SOURCE_SE0 ||
        source == C7X_HWALDB_SOURCE_SE0PP ||
        source == C7X_HWALDB_SOURCE_SE1PP)) {
      return (thames_encoded){c7x_encode_hwalda((c7x_hwalda_fields){
                                 .source = source,
                                 .packet_continue = pc,
                              }),
                              0};
   }

   if (unit == THAMES_UNIT_L2)
      word = 0x00c00062u;
   else
      word = 0x0000208au;

   if (source >= C7X_HWALDB_SOURCE_VB0 && source <= C7X_HWALDB_SOURCE_VB15) {
      num = source - C7X_HWALDB_SOURCE_VB0;
   } else if (unit == THAMES_UNIT_N2 && source >= C7X_HWALDB_SOURCE_VBM0 &&
              source < C7X_HWALDB_SOURCE_VBM0 + 8u) {
      num = source - C7X_HWALDB_SOURCE_VBM0;
      word |= 1u << 19;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){word | (num << 14) | pc, 0};
}
