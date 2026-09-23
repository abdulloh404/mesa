/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// All three use the same field layout; only the low-byte opcode differs:
//   VSTBSVPACKL: 0x92, VSTHSVPACKL: 0xb2, VSTWSVPACKB: 0x12
// Encoding (reference-derived):
//   bits[31:26] = vb_field (0x10 + VB index)
//   bit[25]     = 1 (SA0++ indicator, always set)
//   bit[19]     = is_d_bank (1 for D-bank base, 0 for A-bank)
//   bits[18:16] = base_code (base.num >> 1)
//   bits[15:8]  = 0x6a (fixed SA0++ mode byte)
//   bits[7:0]   = opcode | packet_continue
// Examples:
//   VSTBSVPACKL .D2 VB0,*D0(SA0++) = 0x42086a92
//   VSTBSVPACKL .D2 VB0,*A6(SA0++) = 0x42036a92

#include "vstbsvpackl.h"
#include "c7x_encoder.h"
#include "vsthsvpackl.h"
#include "vstwsvpackb.h"

thames_encoded
asm_VSTBSVPACKL(thames_unit unit, thames_reg src, thames_reg base, uint32_t packet_continue)
{
   (void)unit;
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   /* This form encodes a VB source only. */
   if (src.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   if (base.num > 15u || (base.num & 1u))
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_vstbsvpackl((c7x_vstbsvpackl_fields){.vb_field = vb_field,
                                                                           .is_d = (base.bank == BANK_D) ? 1u : 0u,
                                                                           .bcode = (base.num >> 1u) & 0x7u,
                                                                           .packet_continue = packet_continue}),
                           0, 0};
}

thames_encoded
asm_VSTHSVPACKL(thames_unit unit, thames_reg src, thames_reg base, uint32_t packet_continue)
{
   (void)unit;
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   /* This form encodes a VB source only. */
   if (src.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   if (base.num > 15u || (base.num & 1u))
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_vsthsvpackl((c7x_vsthsvpackl_fields){.vb_field = vb_field,
                                                                           .is_d = (base.bank == BANK_D) ? 1u : 0u,
                                                                           .bcode = (base.num >> 1u) & 0x7u,
                                                                           .packet_continue = packet_continue}),
                           0, 0};
}

thames_encoded
asm_VSTWSVPACKB(thames_unit unit, thames_reg src, thames_reg base, uint32_t packet_continue)
{
   (void)unit;
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   /* This form encodes a VB source only. */
   if (src.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(src);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   /* bcode is base.num>>1 in three bits; base.num above 15 drops the top
    * bit and names a lower base register. */
   if (base.num > 15u || (base.num & 1u))
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_vstwsvpackb((c7x_vstwsvpackb_fields){.vb_field = vb_field,
                                                                           .is_d = (base.bank == BANK_D) ? 1u : 0u,
                                                                           .bcode = (base.num >> 1u) & 0x7u,
                                                                           .packet_continue = packet_continue}),
                           0, 0};
}
