/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VSHLW encoder.
//
// Vector form (.L2): src=VBL, shift=VB/VBM, dst=VB/VBL
// Scalar form (.L1X/.L2X/.S1/.S2): src/shift/dst = scalar banks

#include "vshlw.h"
#include "c7x_encoder.h"
#include "vint_common.h"

/* Vector form: VSHLW .L1/.L2 src,shift,dst (AL/VBL and AM/VBM registers) */
thames_encoded
asm_VSHLW(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t packet_continue)
{
   uint32_t side;
   if (unit == THAMES_UNIT_L1)
      side = 0u;
   else if (unit == THAMES_UNIT_L2)
      side = 1u;
   else
      return THAMES_ENCODING_FAIL();

   uint32_t top4 = c7x_bank_hi_wide(dst);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vshlw((c7x_vshlw_fields){
                              .unknown_top4 = top4,
                              .fieldA = ((dst.num & 3u) << 4) | (c7x_bank_is_long(shift.bank) << 3) | (shift.num >> 2),
                              .fieldB = ((shift.num & 3u) << 4) | (c7x_bank_is_long(src.bank) << 3) | (src.num >> 2),
                              .fieldC = ((src.num & 3u) << 4) | (1u << 2),
                              .unit_select = 0u,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

/* Scalar form: VSHLW .{L1X,L2X,S1,S2} src,shift,dst */
thames_encoded
asm_VSHLW_SCALAR(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t packet_continue)
{
   /* L1/L2 with AL/VBL registers → delegate to vector form */
   if (unit == THAMES_UNIT_L1 || unit == THAMES_UNIT_L2)
      return asm_VSHLW(unit, src, shift, dst, packet_continue);

   uint32_t unit_sel, side;
   uint32_t fB, fC;

   switch (unit) {
   case THAMES_UNIT_L1X:
      unit_sel = 0u;
      side = 0u;
      break;
   case THAMES_UNIT_L2X:
      unit_sel = 0u;
      side = 1u;
      break;
   case THAMES_UNIT_S1:
      unit_sel = 1u;
      side = 0u;
      break;
   case THAMES_UNIT_S2:
      unit_sel = 1u;
      side = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   if (unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X) {
      /* Cross-path: bit[2] flags a base-file src */
      fB = (src.num >> 2) | (c7x_bank_is_base(src.bank) << 2) | ((shift.num & 3u) << 4);
      fC = (c7x_bank_is_base(src.bank) << 2) | ((src.num & 3u) << 4);
   } else {
      /* Same-side S1/S2: bit[3] flags a long-file src, fC bit[2] = 1 */
      fB = (src.num >> 2) | (c7x_bank_is_long(src.bank) << 3) | ((shift.num & 3u) << 4);
      fC = (1u << 2) | ((src.num & 3u) << 4);
   }

   uint32_t top4 = c7x_bank_hi_wide(dst);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vshlw((c7x_vshlw_fields){
                              .unknown_top4 = top4,
                              .fieldA = (shift.num >> 2) | (c7x_bank_is_long(shift.bank) << 3) | ((dst.num & 3u) << 4),
                              .fieldB = fB,
                              .fieldC = fC,
                              .unit_select = unit_sel,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

/* The immediate form: the count sits in the field the three-register form
 * uses for its shift operand, under opcode 0x11a on .L2. */
thames_encoded
asm_VSHLW_I(thames_unit unit, thames_reg src, uint32_t imm, thames_reg dst, uint32_t packet_continue)
{
   uint32_t dst_field, src_field;

   if (unit != THAMES_UNIT_L2)
      return THAMES_ENCODING_FAIL();

   dst_field = vint_dst_field(dst);
   src_field = vint_src_field(src, BANK_VBL);
   if (dst_field == THAMES_VINT_BAD || src_field == THAMES_VINT_BAD)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vshlwi((c7x_vshlwi_fields){.dst = dst_field,
                                                                 .imm = imm,
                                                                 .src1 = src_field,
                                                                 .opcode = 0x11au,
                                                                 .unit = 1u,
                                                                 .packet_continue = packet_continue ? 1u : 0u}),
                           0, 0, 0};
}
