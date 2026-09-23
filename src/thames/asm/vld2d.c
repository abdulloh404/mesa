/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// The instruction word carries the destination in bits[31:26], the offset in
// bits[24:20], the CSTX flag in bit12 and the base register in bits[19:15].

#include "vld2d.h"
#include "c7x_encoder.h"

/* VLD2D .D1 *A0(0),VB0 with every field cleared. */
#define VLD2D_BASE_WORD 0x020004ecu

/* The five-bit base field runs A0-A13, PC at 15, then D0-D15.  A14 and A15
 * have no code of their own, so naming one would assemble as a PC-relative
 * load or as whatever 14 selects. */
static uint32_t
vld2d_base_field(thames_reg base)
{
   if (base.bank == BANK_PC)
      return 0x0Fu;
   if (base.bank == BANK_A && base.num < 14u)
      return base.num;
   if (base.bank == BANK_D && base.num < 16u)
      return 0x10u | base.num;
   return C7X_BANK_HI_INVALID;
}

thames_encoded
asm_VLD2D(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   uint32_t base_field = vld2d_base_field(base);
   if (base_field == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t v = VLD2D_BASE_WORD | ((vb_field & 0x3Fu) << 26) | (base_field << 15) | (packet_continue ? 1u : 0u);

   /* Without CSTX the offset field counts whole doublewords, which reaches
    * 0xf8; with it the field holds the remainder below 32 bytes and the CSTX
    * constant holds the 32-byte units. */
   if ((offset & 7u) == 0u && (offset >> 3u) <= 0x1Fu)
      return (thames_encoded){v | ((offset >> 3u) << 20), 0, 0};

   v |= ((offset & 0x1Fu) << 20) | (1u << 12);
   return thames_make_cstx(v, THAMES_UNIT_D1, offset >> 5u);
}
