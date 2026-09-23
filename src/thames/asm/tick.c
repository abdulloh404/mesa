/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "tick.h"
#include "c7x_encoder.h"

thames_encoded
asm_TICK(uint32_t packet_continue)
{
   return (thames_encoded){c7x_encode_tick((c7x_tick_fields){
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
