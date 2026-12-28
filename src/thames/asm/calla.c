/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Encoding: base 0x00400044 for S1.
// Bit 19 = long register flag (AL vs A).
// Bits [17:14] = register number (0-15).

#include "calla.h"
#include "asm_common.h"
#include "c7x_encoder.h"

thames_encoded
asm_CALLA(thames_unit unit, thames_reg src, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_S1)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_calla((c7x_calla_fields){.is_long = alu_is_long(src.bank) ? 1u : 0u,
                                                               .reg_num = src.num & 0xFu,
                                                               .packet_continue = packet_continue}),
                           0, 0};
}
