/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// PROT encoder.

#include "prot.h"
#include "c7x_encoder.h"

thames_encoded
asm_PROT(uint32_t packet_continue)
{
   return (thames_encoded){c7x_encode_prot((c7x_prot_fields){
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
