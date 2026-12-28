/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VHLMV — vector high-long move.  The VLLMV field packing with a distinct
// opcode; the destination reaches VBM in addition to VB and VBL.  Unit .S2.

#include "vhlmv.h"
#include "c7x_encoder.h"

thames_encoded
asm_VHLMV(uint32_t src1_num, uint32_t src2_num, uint32_t dst_bank, uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t dst_field = c7x_vec_alu_dst_field((thames_reg){dst_bank, dst_num});
   if (dst_field == C7X_VEC_ALU_FIELD_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vhlmv((c7x_vhlmv_fields){.dst = dst_field & 0x3fu,
                                                               .src2 = src2_num & 0x3fu,
                                                               .src1 = src1_num & 0x3fu,
                                                               .packet_continue = packet_continue}),
                           0, 0};
}
