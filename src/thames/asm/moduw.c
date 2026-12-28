/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// MODUW encoder.

#include "moduw.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── public entry point (L1, L1X) ────────────────────────── */

thames_encoded
asm_MODUW(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L1 && unit != THAMES_UNIT_L1X)
      return THAMES_ENCODING_FAIL();

   uint32_t cross = (unit == THAMES_UNIT_L1X) ? 1u : 0u;

   uint32_t src1_bank = src1_r.bank, src1_num = src1_r.num;
   uint32_t src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   /*
    * Field formulas:
    *
    * dst field encodes dst_num % 4 in bits [4:3]
    *   (top4 = dst_num / 4 is already in creg/z).
    *
    * src1 field encodes full src1_num in bits [4:1] with constant bit 0:
    *   src1 = (src1_num << 1) | 1.
    *
    * src2 field encodes src2_num[2:0] in bits [4:2] with a bank flag:
    *   src2[1] = (src1_bank == AL).
    */
   uint32_t is_long_src1 = (src1_bank == BANK_AL) ? 1u : 0u;
   uint32_t is_long_src2 = (uint32_t)alu_is_long(src2_r.bank);

   uint32_t dst_f = ((src2_num >> 3) & 1u) | (is_long_src2 << 2) | ((dst_num & 3u) << 3);
   uint32_t src1_f = (src1_num << 1) | 1u;
   uint32_t src2_f = (is_long_src1 << 1) | ((src2_num & 7u) << 2) | cross;

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_moduw((c7x_moduw_fields){
                              .dst = dst_f,
                              .src1 = src1_f,
                              .src2 = src2_f,
                              .op_field = 0x5u,
                              .opcode = 0x30u,
                              .creg = (top4 >> 1) & 0x7u,
                              .z = top4 & 0x1u,
                              .side = 0u,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}