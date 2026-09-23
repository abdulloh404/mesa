/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// SEBRK — Break streaming engine.
// SEBRK .M2 level, se_index  and  SEBRK .D2 level, se_index
//
// M2 form: base = 0x0000020a, level at bits[16:14] (3-bit), pc at bit[0]
// D2 form: base = 0x02000412, level at bits[17:15] (3-bit), pc at bit[0]
// se_index is not encoded: only stream engine 0 is supported.

#include "sebrk.h"
#include "c7x_encoder.h"

thames_encoded
asm_SEBRK(thames_unit unit, uint32_t level, uint32_t se_index, uint32_t packet_continue)
{
   (void)se_index;
   uint32_t pc = packet_continue ? 1u : 0u;

   if (unit == THAMES_UNIT_M2) {
      return (thames_encoded){c7x_encode_sebrk_m2((c7x_sebrk_m2_fields){
                                 .level = level & 7u,
                                 .packet_continue = pc,
                              }),
                              0};
   }
   if (unit == THAMES_UNIT_D2) {
      return (thames_encoded){c7x_encode_sebrk_d2((c7x_sebrk_d2_fields){
                                 .level = level & 7u,
                                 .packet_continue = pc,
                              }),
                              0};
   }
   return THAMES_ENCODING_FAIL();
}
