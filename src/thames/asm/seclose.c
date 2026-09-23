/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// SECLOSE - Close a Streaming Engine
// Fixed opcode with SE index at bit 20, packet_continue at bit 0.

#include "seclose.h"
#include "c7x_encoder.h"

thames_encoded
asm_SECLOSE(uint32_t se_index, uint32_t packet_continue)
{
   return (thames_encoded){
      c7x_encode_seclose((c7x_seclose_fields){.se_index = se_index & 1u, .packet_continue = packet_continue}), 0};
}
