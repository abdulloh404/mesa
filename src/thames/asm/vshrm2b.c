/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// The VSHRM1B encoding with the stride field set to 2 bytes.

#include "vshrm2b.h"
#include "vshrm1b.h"

thames_encoded
asm_VSHRM2B(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t packet_continue)
{
   return thames_vshrm_encode(unit, src, shift, dst, 1u, packet_continue);
}
