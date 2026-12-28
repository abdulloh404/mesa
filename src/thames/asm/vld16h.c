/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Encoding: same structure as VLD8W (SA1++ form) but base constant + mode adjusted.
// Base: 0x0210002cu | 0x20 = 0x0210002c (bit5 already set), mode byte = 0x65 (even) or 0xe5 (odd).
//
// Example: VLD16H .D1 *A6(SA1++),VBL0 = 0xd213652c
// vs VLD32B SA1++ *A6(SA1++),VBL0 = 0xd213650c (bit5=1 added for 16H).

#include "vld16h.h"
#include "c7x_encoder.h"
#include "vld32b.h"

thames_encoded
asm_VLD16H(thames_reg base, thames_reg dst, uint32_t packet_continue)
{
   /* Only A-bank base supported (SA1 mode) */
   if (base.bank != BANK_A)
      return THAMES_ENCODING_FAIL();

   if (dst.bank != BANK_VBL && dst.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vld16h((c7x_vld16h_fields){.vb_field = vb_field,
                                                                 .base_code = (base.num >> 1u) & 0x7u,
                                                                 .base_lsb = base.num & 1u,
                                                                 .packet_continue = packet_continue}),
                           0, 0};
}

/* SA2++ form: VLD16H .D1 *Rn(SA2++),VBLx
 * Encoding: same as VLD32B_SA2(base, postinc=1, dst, pc) with bit5 set (+0x20).
 * Example: VLD16H .D1 *D0(SA2++),VBL0 = 0xd228652c
 * vs VLD32B SA2++ *D0(SA2++),VBL0 = 0xd228650c (bit5 added). */
thames_encoded
asm_VLD16H_SA2_PI(thames_reg base, thames_reg dst, uint32_t packet_continue)
{
   thames_encoded r = asm_VLD32B_SA2(base, 1u /* postinc */, dst, packet_continue);
   if (r.word == 0u)
      return r;     /* propagate FAIL */
   r.word |= 0x20u; /* halfword-bit: distinguishes VLD16H from VLD32B */
   return r;
}
