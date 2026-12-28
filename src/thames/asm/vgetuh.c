/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VGETUH (get unsigned half-word) is VGETUB (get unsigned byte) with the
// element-size bit (bit 5) set; the operand fields are identical.

#include "vgetuh.h"
#include "vgetub.h"

thames_encoded
asm_VGETUH(uint32_t cucr_index, uint32_t imm, thames_reg dst, uint32_t packet_continue)
{
   thames_encoded e = asm_VGETUB(cucr_index, imm, dst, packet_continue);
   e.word |= 0x20u; /* half-word element size */
   return e;
}
