/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Fixed: base register encoding uses bits[19:15] = {is_d_bank, reg_num[3:0]},
// not the 3-bit base_code from XML.

#include "vst32b.h"
#include "c7x_encoder.h"

thames_encoded
asm_VST32B(thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue)
{
   /* Accept A-bank and D-bank base registers */
   if (base.bank != BANK_D && base.bank != BANK_A)
      return THAMES_ENCODING_FAIL();

   /* A store reads its source only from the full VB file.  The VBL and VBM
    * files have their own field values on the load side, but the store's
    * source field has no encoding for them, so the assembler refuses a VBLn
    * or VBMn source.  c7x_vec_reg_field still returns the load-side value for
    * them, so refuse them here before it is consulted. */
   if (src.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();

   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   uint32_t is_d_bank = (base.bank == BANK_D) ? 1u : 0u;
   uint32_t base_num = base.num & 0xFu;

   /* offset_code holds 0xF when there is no offset; otherwise only bits 3
    * and 4 of the offset fit, and the rest goes into a CSTX word. */
   uint32_t is_cstx = (offset != 0u) ? 1u : 0u;
   uint32_t offset_code = is_cstx ? ((((offset >> 4u) & 1u) << 4) | (((offset >> 3u) & 1u) << 3)) : 0xFu;

   uint32_t v = c7x_encode_vst32b((c7x_vst32b_fields){
      .vb_reg = vb_field,
      .offset_code = offset_code,
      .is_d_bank = is_d_bank,
      .base_num = base_num,
      .cstx = is_cstx,
      .packet_continue = packet_continue ? 1u : 0u,
   });

   if (!is_cstx)
      return (thames_encoded){v, 0, 0};
   return thames_make_cstx(v, THAMES_UNIT_D2, offset >> 5);
}

/* Post-increment form: VST32B .D2 VBx,*Dx++(offset)
 * bits[19:15] = {is_d_bank, reg_num[3:0]} same as normal form.
 * bit14=1 (PI flag). Increment is always 0x20 (store size), no CSTX needed.
 */
thames_encoded
asm_VST32B_PI(thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue)
{
   if (base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   /* Post-increment only supports VB sources, not VBL/VBM. */
   if (src.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();

   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   uint32_t base_num = base.num & 0xFu;

   return (thames_encoded){c7x_encode_vst32b((c7x_vst32b_fields){
                              .vb_reg = vb_field,
                              .offset_code = 0xFu,
                              .is_d_bank = 1u,
                              .base_num = base_num,
                              .post_increment = 1u,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

thames_encoded
asm_VST32B_SA(thames_reg src, thames_reg base_r, uint32_t packet_continue)
{
   if (base_r.bank != BANK_A && base_r.bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   if (src.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();

   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   uint32_t is_d_bank = (base_r.bank == BANK_D) ? 1u : 0u;
   uint32_t base_num = base_r.num & 0xFu;

   return (thames_encoded){c7x_encode_vst32b_sa((c7x_vst32b_sa_fields){
                              .vb_reg = vb_field,
                              .is_d_bank = is_d_bank,
                              .base_num = base_num,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
