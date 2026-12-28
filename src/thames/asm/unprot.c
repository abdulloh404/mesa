/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Base constant 0x0002484e, immediate at bits[25:20].

#include "unprot.h"
#include "c7x_encoder.h"

thames_encoded
asm_UNPROT(uint32_t imm, uint32_t packet_continue)
{
   return (thames_encoded){c7x_encode_unprot((c7x_unprot_fields){
                              .imm = imm & 0x3Fu,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
