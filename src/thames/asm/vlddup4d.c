/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Loads 4 doubles and duplicates, storing into a VBL register.
// Field layout identical to VLDDUP32B; only the base constant differs.
//   bits[31:26] = vb_field: VBL=0x34+n, VBM=0x3C+n, VB=0x10+n
//   bit25 = 1 (from base_const)
//   bit24 = (offset>>4)&1
//   bits[19:15] = {is_d_bank, reg_num[3:0]}
//   D1 unit base constant: 0x020008EC
//   D2 unit base constant: 0x020008F4

#include "vlddup4d.h"
#include "c7x_encoder.h"

thames_encoded
asm_VLDDUP4D(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_vlddup4d((c7x_vlddup4d_fields){.vb_field = vb_field,
                                                                     .offset_bit4 = (offset >> 4u) & 1u,
                                                                     .offset_bit1 = (offset >> 1u) & 1u,
                                                                     .offset_bit0 = (offset >> 0u) & 1u,
                                                                     .is_d = (base.bank == BANK_D) ? 1u : 0u,
                                                                     .base_num = base.num & 0xFu,
                                                                     .packet_continue = packet_continue}),
                           0, 0};
}

thames_encoded
asm_VLDDUP4D_D2(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_vlddup4d_d2((c7x_vlddup4d_d2_fields){.vb_field = vb_field,
                                                                           .offset_bit4 = (offset >> 4u) & 1u,
                                                                           .offset_bit1 = (offset >> 1u) & 1u,
                                                                           .offset_bit0 = (offset >> 0u) & 1u,
                                                                           .is_d = (base.bank == BANK_D) ? 1u : 0u,
                                                                           .base_num = base.num & 0xFu,
                                                                           .packet_continue = packet_continue}),
                           0, 0};
}
