/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Example: VLDDUP16H .D1 *D15(0x10),VBL0 = 0xd28f89ac
//
// Differs from VLDDUP32B (base 0x02000a0c) in the type code bits:
//   VLDDUP16H base: 0x020009ac (bits 9/8/7/5 differ)
//
// The offset field is tiny: bits 24:23 hold offset[5:4] directly.  An
// offset that does not fit there is constant-extended — bit 12 flags the
// extension, bits 24:22 then hold offset[4:2], and offset[31:5] rides a
// CSTX word on the unit's side.

#include "vlddup16h.h"
#include "c7x_encoder.h"

thames_encoded
asm_VLDDUP16H(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   if (dst.bank != BANK_VBL && dst.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   /* Neither the inline field nor the extended form carries offset bits
    * 1:0, so an offset with them set has no word. */
   if (offset & 3u)
      return THAMES_ENCODING_FAIL();

   uint32_t word = c7x_encode_vlddup16h((c7x_vlddup16h_fields){.vb_field = vb_field,
                                                               .offset_bit4 = 0u,
                                                               .is_d = (base.bank == BANK_D) ? 1u : 0u,
                                                               .base_num = base.num & 0xFu,
                                                               .packet_continue = packet_continue});

   if ((offset & ~0x30u) == 0u) {
      /* Fits the inline field: bits 24:23 = offset[5:4]. */
      word |= ((offset >> 4u) & 1u) << 23u;
      word |= ((offset >> 5u) & 1u) << 24u;
      return (thames_encoded){word, 0, 0};
   }

   /* Constant-extended: bits 24:22 = offset[4:2], offset[31:5] in CSTX. */
   word |= 1u << 12u;
   word |= ((offset >> 2u) & 1u) << 22u;
   word |= ((offset >> 3u) & 1u) << 23u;
   word |= ((offset >> 4u) & 1u) << 24u;
   return thames_make_cstx(word, THAMES_UNIT_D1, offset >> 5u);
}
