/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// ADDAW .D1 src1,src2,dst: scaled-word address computation.

#include "addaw.h"
#include "asm_common.h"
#include "c7x_encoder.h"

thames_encoded
asm_ADDAW(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_D1)
      return THAMES_ENCODING_FAIL();

   uint32_t src1_num = src1_r.num;
   uint32_t src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank;
   uint32_t dst_num = dst_r.num;

   uint32_t is_D_src1 = (src1_r.bank == BANK_D) ? 1u : 0u;
   uint32_t is_D_src2 = (src2_r.bank == BANK_D) ? 1u : 0u;

   uint32_t dst_f = ((dst_num & 3u) << 3) | (is_D_src2 << 2) | ((src2_num >> 3) & 1u);
   uint32_t src1_f = (src1_num << 1);
   uint32_t src2_f = ((src2_num & 7u) << 2) | (is_D_src1 << 1);

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_subah((c7x_subah_fields){
                              .dst = dst_f,
                              .src1 = src1_f,
                              .src2 = src2_f,
                              .op_field = 0x8u,
                              .opcode = 0x4Fu,
                              .creg = (top4 >> 1) & 0x7u,
                              .z = top4 & 0x1u,
                              .side = 0u,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
