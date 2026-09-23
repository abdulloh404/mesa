/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Same field layout as VLD2D: destination in bits[31:26], offset in
// bits[24:20], CSTX flag in bit12, base register in bits[19:15], plus the
// post-increment flag in bit14.

#include "vld16b.h"
#include "c7x_encoder.h"

/* VLD16B .D1 *A0++(0),VB0 with every field cleared. */
#define VLD16B_PI_BASE_WORD 0x0200448cu

/* A0-A13 then D0-D15, the same field VLD2D uses; the two codes above A13 are
 * not A14 and A15 and there is no post-increment PC form either. */
static uint32_t
vld16b_base_field(thames_reg base)
{
   if (base.bank == BANK_A && base.num < 14u)
      return base.num;
   if (base.bank == BANK_D && base.num < 16u)
      return 0x10u | base.num;
   return C7X_BANK_HI_INVALID;
}

thames_encoded
asm_VLD16B_PI(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   uint32_t base_field = vld16b_base_field(base);
   if (base_field == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t v = VLD16B_PI_BASE_WORD | ((vb_field & 0x3Fu) << 26) | (base_field << 15) | (packet_continue ? 1u : 0u);

   /* The offset field counts bytes, so it covers 0..0x1f on its own; past
    * that the CSTX constant carries the 32-byte units and the field keeps
    * the remainder. */
   if (offset <= 0x1Fu)
      return (thames_encoded){v | (offset << 20), 0, 0};

   v |= ((offset & 0x1Fu) << 20) | (1u << 12);
   return thames_make_cstx(v, THAMES_UNIT_D1, offset >> 5u);
}
