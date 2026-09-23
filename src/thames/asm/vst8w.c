/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

//
// Base constant 0x02F00D52 (offset=0, non-CSTX mode has bits[23:20]=0xF).
// bits[31:26] = vb_field (VB: 0x10+num)
// bits[19:15] = {is_d_bank, reg_num[3:0]}
// bit[0] = packet_continue
//
// CSTX mode (offset > 0): bits[23:20] cleared, bit23=(offset>>3)&1,
// bit24=(offset>>4)&1, bit12=1, CSTX value = offset>>5.

#include "vst8w.h"
#include "c7x_encoder.h"

thames_encoded
asm_VST8W(thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   if (src.bank != BANK_VB && src.bank != BANK_VBL)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t is_d_bank = (base.bank == BANK_D) ? 1u : 0u;
   uint32_t base_num = base.num & 0xFu;

   uint32_t is_cstx = (offset != 0u) ? 1u : 0u;
   uint32_t offset_code = is_cstx ? ((((offset >> 4u) & 1u) << 4) | (((offset >> 3u) & 1u) << 3)) : 0xFu;

   uint32_t v = c7x_encode_vst8w((c7x_vst8w_fields){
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

/* SA0++ streaming offset form: VST8W .D2 src, *base(SA0++) */
thames_encoded
asm_VST8W_SA0PP(thames_reg src, thames_reg base, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   if (src.bank != BANK_VB && src.bank != BANK_VBL)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t is_d_bank = (base.bank == BANK_D) ? 1u : 0u;
   uint32_t base_num = base.num & 0xFu;

   return (thames_encoded){c7x_encode_vst8w_sa0pp((c7x_vst8w_sa0pp_fields){
                              .vb_reg = vb_field,
                              .is_d_bank = is_d_bank,
                              .base_num = base_num,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0, 0};
}
