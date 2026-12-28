/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/vgetub.py.

#include "vgetub.h"
#include "c7x_encoder.h"

thames_encoded
asm_VGETUB(uint32_t cucr_index, uint32_t imm, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field = (dst.num << 2u) | (imm >> 4u);
   uint32_t imm_low = imm & 0xFu;

   uint32_t word = c7x_encode_vgetub((c7x_vgetub_fields){
      .dst_field = dst_field,
      .imm_low = imm_low,
      .cucr = cucr_index,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   if (dst.bank == BANK_B)
      word = word & ~0xe0000000u; /* B-bank: clear bits[31:29] */
   else if (dst.bank == BANK_BM)
      word = (word & ~0xf0000000u) | 0x80000000u | (((dst.num >> 2u) & 1u) << 28u);
   return (thames_encoded){word, 0};
}
