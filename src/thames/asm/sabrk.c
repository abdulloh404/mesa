/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// SABRK .C2 level, sa_index  — Break streaming address generator.
//
// Encoding: base=0x0000308e | (sa_index[1:0]<<20) | (level[2:0]<<14) | pc
// - sa_index at bits[21:20], range 0-3
// - level at bits[16:14], range 0-5
// - packet_continue at bit[0]
// - Unit .C2: bits[3:1]=111 (always)

#include "sabrk.h"
#include "c7x_encoder.h"

thames_encoded
asm_SABRK(uint32_t level, uint32_t sa_index, uint32_t packet_continue)
{
   return (thames_encoded){c7x_encode_sabrk((c7x_sabrk_fields){
                              .level = level & 0x7u,
                              .sa_index = sa_index & 0x3u,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

thames_encoded
asm_SABRK_M2(uint32_t level, uint32_t sa_index, uint32_t packet_continue)
{
   /* Same field layout as C2 variant but with M2 base constant 0x0000024a */
   uint32_t word = 0x0000024au | ((sa_index & 0x3u) << 20) | ((level & 0x7u) << 14) | (packet_continue ? 1u : 0u);
   return (thames_encoded){word, 0};
}
