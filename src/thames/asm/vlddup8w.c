/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Encoding:
//   b31:26  = vb_field (VBL: 0x34+num, VBM: 0x3C+num)
//   b25:22  = 8 (constant)
//   b21:14  = (is_d_bank * 16 + base.num) * 2
//   b13:8   = 0x09 (constant)
//   b7:0    = 0x4c for D1 (bit3=1), 0x54 for D2 (bit4=1)
//   b0      = packet_continue

#include "vlddup8w.h"
#include "c7x_encoder.h"

thames_encoded
asm_VLDDUP8W(uint32_t unit, thames_reg base, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t base_total = ((base.bank == BANK_D) ? 16u : 0u) + base.num;

   return (thames_encoded){c7x_encode_vlddup8w((c7x_vlddup8w_fields){
                              .vb_reg = vb_field,
                              .base_num = base_total,
                              .unit_bits = (unit == THAMES_UNIT_D2) ? 2u : 1u,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0, 0};
}
