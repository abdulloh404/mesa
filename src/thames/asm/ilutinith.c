/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

//
// Instruction: ILUTINITH .S2X A1,VBL0,0
//
// All fields are constant; only the packet-continue bit varies.
// Base word (pc=0): 0x02047ae6

#include "ilutinith.h"
#include "c7x_encoder.h"

thames_encoded
asm_ILUTINITH(uint32_t packet_continue)
{
   return (thames_encoded){c7x_encode_ilutinith((c7x_ilutinith_fields){.packet_continue = packet_continue}), 0};
}
