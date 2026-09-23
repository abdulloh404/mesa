/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "vst4d.h"
#include "c7x_encoder.h"

thames_encoded
asm_VST4D(thames_unit unit, thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue)
{
   if (base.bank != BANK_D && base.bank != BANK_A) {
      return THAMES_ENCODING_FAIL();
   }

   /* This form encodes a VB source only. */
   if (src.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   uint32_t base_code = base.num >> 1u;

   /* Bit layout:
    * bits[31:26] = vb_reg, bits[24:20] = offset[4:0] (or 0xF when offset=0),
    * bit[19] = 1 for D-bank base, 0 for A-bank base,
    * bit[18:16] = base.num >> 1, bit[15] = base.num & 1,
    * bit[12] = 1 when offset > 0, bit[0] = packet_continue. */
   uint32_t is_cstx = (offset != 0u) ? 1u : 0u;

   uint32_t word = c7x_encode_vst4d((c7x_vst4d_fields){
      .vb_reg = vb_field,
      .offset_code = is_cstx ? (offset & 0x1Fu) : 0xFu,
      .is_d_bank = (base.bank == BANK_D) ? 1u : 0u,
      .base_code = base_code,
      .base_lsb = base.num & 1u,
      .cstx = is_cstx,
      .packet_continue = packet_continue ? 1u : 0u,
   });

   /* VST4D always requires CSTX when offset > 0 (even for small offsets). */
   if (!is_cstx)
      return (thames_encoded){word, 0, 0};
   return thames_make_cstx(word, unit, offset >> 5);
}
