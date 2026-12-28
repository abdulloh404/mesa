/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Fixed: base register encoding uses bits[19:15] = {is_d_bank, reg_num[3:0]},
// not the 3-bit base_code from XML.
// Offset encoding: bit24=(offset>>4)&1, bit21=(offset>>1)&1, bit20=(offset>>0)&1.
// D1 unit uses base constant 0x02000a0c; D2 uses 0x02000a14.

#include "vlddup32b.h"
#include "c7x_encoder.h"

static thames_encoded
_vlddup32b_encode(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue, int is_d2)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t is_d_bank = (base.bank == BANK_D) ? 1u : 0u;
   uint32_t base_num = base.num & 0xFu;
   uint32_t pc = packet_continue ? 1u : 0u;

   /* The inline offset field holds only offset[4], [1] and [0]; a larger
    * offset is constant-extended (bit 12 flags it, bits 24:22 then hold
    * offset[4:2], and offset[31:5] rides a CSTX word on the unit's side). */
   int cstx = (offset & ~0x13u) != 0u;
   uint32_t inl_b4 = cstx ? 0u : ((offset >> 4u) & 1u);
   uint32_t word;

   if (is_d2) {
      word = c7x_encode_vlddup32b_d2((c7x_vlddup32b_d2_fields){
         .vb_field = vb_field,
         .offset_bit4 = inl_b4,
         .offset_bit1 = (offset >> 1u) & 1u,
         .offset_bit0 = (offset >> 0u) & 1u,
         .is_d_bank = is_d_bank,
         .base_num = base_num,
         .packet_continue = pc,
      });
   } else {
      word = c7x_encode_vlddup32b((c7x_vlddup32b_fields){
         .vb_field = vb_field,
         .offset_bit4 = inl_b4,
         .offset_bit1 = (offset >> 1u) & 1u,
         .offset_bit0 = (offset >> 0u) & 1u,
         .is_d_bank = is_d_bank,
         .base_num = base_num,
         .packet_continue = pc,
      });
   }

   if (!cstx)
      return (thames_encoded){word, 0, 0};

   word |= 1u << 12u;
   word |= ((offset >> 2u) & 1u) << 22u;
   word |= ((offset >> 3u) & 1u) << 23u;
   word |= ((offset >> 4u) & 1u) << 24u;
   return thames_make_cstx(word, is_d2 ? THAMES_UNIT_D2 : THAMES_UNIT_D1, offset >> 5u);
}

thames_encoded
asm_VLDDUP32B(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   return _vlddup32b_encode(base, offset, dst, packet_continue, 0);
}

thames_encoded
asm_VLDDUP32B_D2(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   return _vlddup32b_encode(base, offset, dst, packet_continue, 1);
}
