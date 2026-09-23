/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// NOP encoder.

#include "nop.h"
#include "c7x_encoder.h"

thames_encoded
asm_NOP(uint32_t count, int packet_continue)
{
   uint32_t count_field = (count - 1u) & 0xfffu;
   return (thames_encoded){
      c7x_encode_nop((c7x_nop_fields){.count = count_field, .packet_continue = packet_continue ? 1u : 0u}), 0};
}
