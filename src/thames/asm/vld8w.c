/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/vld8w.py.

#include "vld8w.h"
#include "c7x_encoder.h"

/* SA post-increment form (original) */
thames_encoded
asm_VLD8W(uint32_t base_num, thames_reg vb_r, uint32_t packet_continue)
{
   uint32_t vb_bank = vb_r.bank;

   if (vb_bank != BANK_VB && vb_bank != BANK_VBL && vb_bank != BANK_VBM)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(vb_r);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t base_code = base_num >> 1u;
   uint32_t base_mode = 0x65u | ((base_num & 1u) << 7u);

   return (thames_encoded){c7x_encode_vld8w((c7x_vld8w_fields){
                              .vb_reg = vb_field,
                              .base_code = base_code,
                              .base_mode = base_mode,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

/* Offset form: VLD8W .D1 *base(offset),dst
 * bits[19:15] = {is_d_bank, reg_num[3:0]}
 * Base constant 0x0200054c. */
thames_encoded
asm_VLD8W_OFF(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   if (dst.bank != BANK_VB && dst.bank != BANK_VBL && dst.bank != BANK_VBM)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t is_d_bank = (base.bank == BANK_D) ? 1u : 0u;
   uint32_t base_num = base.num & 0xFu;

   uint32_t v = 0x0200054cu;
   v |= ((vb_field & 0x3Fu) << 26);
   v |= (is_d_bank << 19);
   v |= (base_num << 15);
   v |= (packet_continue ? 1u : 0u);

   if (offset < 0x80u) {
      v |= ((offset >> 4u) & 0x7u) << 22u;
      return (thames_encoded){v, 0, 0};
   }

   v |= (((offset >> 3u) & 0x1u) << 23);
   v |= (((offset >> 4u) & 0x1u) << 24);
   v |= (1u << 12);
   return thames_make_cstx(v, THAMES_UNIT_D1, offset >> 5);
}
