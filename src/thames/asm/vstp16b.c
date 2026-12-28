/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Bit layout mirrors VSTP32B but with base constant 0x03000c92 instead of
// 0x03000d12 (different element-size bits in the lower byte).
//
// Example: VSTP16B .D2 P0,VB0,*D0(0) = 0x43080c92
// vs VSTP32B .D2 P0,VB0,*D0(0) = 0x43080d12

#include "vstp16b.h"
#include "asm_common.h"
#include "c7x_encoder.h"

thames_encoded
asm_VSTP16B(thames_unit unit, uint32_t preg, thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue)
{
   (void)unit;   /* always D2 */
   (void)offset; /* only offset 0 is encoded */
   if (base.bank != BANK_D && base.bank != BANK_A)
      return THAMES_ENCODING_FAIL();

   /* This form encodes a VB source only. */
   if (src.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vstp16b((c7x_vstp16b_fields){.vb_field = vb_field,
                                                                   .preg = preg & 7u,
                                                                   .is_d = (base.bank == BANK_D) ? 1u : 0u,
                                                                   .base_code = (base.num >> 1u) & 0x7u,
                                                                   .base_lsb = base.num & 1u,
                                                                   .packet_continue = packet_continue}),
                           0, 0};
}
