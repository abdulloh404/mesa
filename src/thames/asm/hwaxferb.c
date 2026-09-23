/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWAXFERB - Byte-masked Transfer

#include "hwaxferb.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWAXFERB(thames_unit unit, uint32_t xfer_src, uint32_t psa_num, uint32_t advance, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L1 && unit != THAMES_UNIT_N1) {
      return THAMES_ENCODING_FAIL();
   }
   if (xfer_src > C7X_MMA_XFER_SRC_LAST) {
      return THAMES_ENCODING_FAIL();
   }
   if (psa_num > 3) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t word = c7x_encode_hwaxferb((c7x_hwaxferb_fields){
      .xfer_src = xfer_src,
      .psa_num = psa_num,
      .advance = advance ? 1u : 0u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   /* The column-flow execs transfer on .N1.  It shares the PSA-mask and
    * source fields with .L1; only the fixed opcode/unit bits differ (…20c8
    * against .L1's …0060), and they sit clear of every variable field, so
    * retarget the .L1-based word by swapping the two constants. */
   if (unit == THAMES_UNIT_N1)
      word = (word & ~0x51e00060u) | 0x500020c8u;
   return (thames_encoded){word, 0};
}
