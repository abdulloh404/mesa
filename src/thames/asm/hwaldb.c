/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWALDB encoder.

#include "hwaldb.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWALDB(thames_unit unit, uint32_t source, uint32_t packet_continue)
{
   uint32_t pc = packet_continue ? 1u : 0u;

   /* The streaming-engine and VBL sources are .L2-only forms — VBL is the
    * sub-bank the .L2 unit reaches — and share the c7x_encode_hwaldb layout,
    * where the source field already carries the VBL/SE code. */
   if (source == C7X_HWALDB_SOURCE_SE0 || source == C7X_HWALDB_SOURCE_SE0PP || source == C7X_HWALDB_SOURCE_SE1PP ||
       source < 16u /* VBLn */) {
      if (unit != THAMES_UNIT_L2)
         return THAMES_ENCODING_FAIL();
      return (thames_encoded){c7x_encode_hwaldb((c7x_hwaldb_fields){
                                 .source = source,
                                 .packet_continue = pc,
                              }),
                              0};
   }

   /* A VB or VBM source takes a base constant per unit — .L2 loads a VB
    * register from 0x00c000a2, .N2 from 0x0010200a — with the register
    * number in a four-bit field at bits[17:14] (VB0-VB15); both base
    * constants leave those bits clear.  The .N2 unit reaches VBM, marked by
    * bit19, where .L2 reaches VBL. */
   uint32_t bank, num;
   if (source >= C7X_HWALDB_SOURCE_VB0 && source < C7X_HWALDB_SOURCE_VBM0) {
      bank = BANK_VB;
      num = source - C7X_HWALDB_SOURCE_VB0;
   } else if (source >= C7X_HWALDB_SOURCE_VBM0 && source < C7X_HWALDB_SOURCE_VBM0 + 16u) {
      bank = BANK_VBM;
      num = source - C7X_HWALDB_SOURCE_VBM0;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t base;
   if (unit == THAMES_UNIT_L2)
      base = 0x00c000a2u;
   else if (unit == THAMES_UNIT_N2)
      base = 0x0010200au;
   else
      return THAMES_ENCODING_FAIL();

   if (bank == BANK_VBM) {
      if (thames_unit_alt_vec_bank(unit) != BANK_VBM)
         return THAMES_ENCODING_FAIL();
      base |= (1u << 19);
   }

   return (thames_encoded){base | ((num & 0xFu) << 14) | pc, 0};
}
