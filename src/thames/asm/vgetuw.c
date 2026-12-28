/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

//
// Same encoding as VGETUB but with base 0xc0001eceu (bit 6 set vs VGETUB's 0xc0001e8eu).
// Supports BL, B, and BM bank destinations.

#include "vgetuw.h"
#include "c7x_encoder.h"

thames_encoded
asm_VGETUW(uint32_t cucr_index, uint32_t imm, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field = (dst.num << 2u) | (imm >> 4u);
   uint32_t imm_low = imm & 0xFu;

   /* Use VGETUB encoding then flip bit 6 to select 32-bit width */
   uint32_t word = c7x_encode_vgetub((c7x_vgetub_fields){
                      .dst_field = dst_field,
                      .imm_low = imm_low,
                      .cucr = cucr_index,
                      .packet_continue = packet_continue ? 1u : 0u,
                   }) ^
                   0x40u; /* bit 6: 0 = byte, 1 = word */

   if (dst.bank == BANK_B)
      word = word & ~0xe0000000u;
   else if (dst.bank == BANK_BM)
      word = (word & ~0xf0000000u) | 0x80000000u | (((dst.num >> 2u) & 1u) << 28u);
   return (thames_encoded){word, 0};
}
