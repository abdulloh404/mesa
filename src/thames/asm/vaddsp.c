/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Encoding: (vb(dst)<<26) | (vb(src2)<<20) | (vb(src1)<<14) | 0x0000180e
// where vb(r) = r.num + (VBM:+0x20, VBL:+0x30, VB:+0x00).
// VBL is a destination-only bank on this unit.

#include "vaddsp.h"
#include "c7x_encoder.h"

thames_encoded
asm_VADDSP(thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   uint32_t src1_field = c7x_vec_alu_src_field(src1);
   uint32_t src2_field = c7x_vec_alu_src_field(src2);
   uint32_t dst_field = c7x_vec_alu_dst_field(dst);
   if (src1_field == C7X_VEC_ALU_FIELD_INVALID || src2_field == C7X_VEC_ALU_FIELD_INVALID ||
       dst_field == C7X_VEC_ALU_FIELD_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vaddsp((c7x_vaddsp_fields){.dst = dst_field,
                                                                 .src2 = src2_field,
                                                                 .src1 = src1_field,
                                                                 .packet_continue = packet_continue}),
                           0, 0, 0};
}
