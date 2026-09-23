/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Bit layout mirrors VST32B but with predicate register in bits[23:21].
// bit[19] = 1 for D-bank base, 0 for A-bank base; bit[15] = base.num & 1.

#include "vstp32b.h"
#include "asm_common.h"
#include "c7x_encoder.h"

thames_encoded
asm_VSTP32B(thames_unit unit, uint32_t preg, thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue)
{
   (void)unit; /* always D2 */
   if (base.bank != BANK_D && base.bank != BANK_A)
      return THAMES_ENCODING_FAIL();

   /* This form encodes a VB source only. */
   if (src.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   /* base_code is base.num>>1 in three bits plus base_lsb; base.num above 15
    * drops bit 4 and names a base register 16 lower. */
   if (base.num > 15u)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vstp32b((c7x_vstp32b_fields){.vb_field = vb_field,
                                                                   .preg = preg & 7u,
                                                                   .is_d = (base.bank == BANK_D) ? 1u : 0u,
                                                                   .base_code = (base.num >> 1u) & 0x7u,
                                                                   .base_lsb = base.num & 1u,
                                                                   .packet_continue = packet_continue}),
                           0, 0};
}
