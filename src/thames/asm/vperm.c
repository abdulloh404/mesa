/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Encoders for VPERM and 4-operand VPERM variants (VPERMHH, VPERMLL, VPERMEEB,
// VPERMOOB, VPERMEEH, VPERMOOH).  All are .C2-unit-only instructions.
//
// VPERM src1, src2, dst  (3-operand): dst[i] = src2[src1[i]], one control
// byte per destination byte.  A control byte past the vector gives zero and
// one with bit 7 set gives 0xff.
//
// VPERMHH/VPERMLL/VPERMEEB/VPERMOOB/VPERMEEH/VPERMOOH CUCR0,VBMx,VBMy,VBz:
//   b31:27 = vbz_num >> 1
//   b26    = vbz_num & 1
//   b25:22 = 0b1000 (8)
//   b21:18 = (vbmy_num << 2) | 2  (vbmy encodes bits[21:20]; bits[19:18] = 0b10)
//   b15:14 = vbmx_num
//   b13:8  = variant opcode byte
//   b7:0   = 0x0e  (constant)

#include "vperm.h"
#include <stdint.h>
#include "c7x_encoder.h"
#include "vint_common.h"

thames_encoded
asm_VPERM(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field, src1_field, src2_field;

   if (unit != THAMES_UNIT_C2)
      return THAMES_ENCODING_FAIL();

   dst_field = vint_dst_field(dst);
   src1_field = vint_src_field(src1, BANK_VBM);
   src2_field = vint_src_field(src2, BANK_VBM);
   if (dst_field == THAMES_VINT_BAD || src1_field == THAMES_VINT_BAD || src2_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vperm((c7x_vperm_fields){.dst = dst_field,
                                                               .src2 = src2_field,
                                                               .src1 = src1_field,
                                                               .packet_continue = packet_continue ? 1u : 0u}),
                           0};
}

static thames_encoded
vperm4_encode(thames_unit unit, uint32_t vbmx_num, uint32_t vbmy_num, uint32_t vbz_num, uint32_t opcode,
              uint32_t low_hi2, uint32_t src2_is_vbm, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_C2)
      return THAMES_ENCODING_FAIL();

   if (vbmx_num > 3u || vbmy_num > 3u)
      return THAMES_ENCODING_FAIL();

   uint32_t w = c7x_encode_vperm4((c7x_vperm4_fields){
      .dst_hi = vbz_num >> 1,
      .dst_lsb = vbz_num & 1u,
      .src_y = (vbmy_num << 2) | 2u, /* vbmy into b21:20, b19:18 = 0b10 */
      .src_x = vbmx_num & 3u,
      .opcode = opcode,
      .low_hi2 = low_hi2,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   /* src1 index bit 2 (VBM4..VBM7) sits at b16, above the two-bit src_x. */
   w |= (vbmx_num & 4u) << 14;
   /* The encoder's base word sets the src2 sub-file bit (b25) for a VBM
    * source; a VB source clears it. */
   if (!src2_is_vbm)
      w &= ~(1u << 25);
   return (thames_encoded){w, 0};
}

thames_encoded
asm_VPERM4(thames_unit unit, uint32_t vbmx_num, uint32_t vbmy_num, uint32_t vbz_num, uint32_t opcode,
           uint32_t src2_is_vbm, uint32_t packet_continue)
{
   return vperm4_encode(unit, vbmx_num, vbmy_num, vbz_num, opcode, 0u, src2_is_vbm, packet_continue);
}

thames_encoded
asm_VHPACKL(thames_unit unit, uint32_t vbmx_num, uint32_t vbmy_num, uint32_t vbl_flat, uint32_t packet_continue)
{
   /* Same layout as VPERM4 but opcode=0x28 and low byte 0x6e rather than 0x0e */
   return vperm4_encode(unit, vbmx_num, vbmy_num, vbl_flat, 0x28u, 3u, 1u, packet_continue);
}
