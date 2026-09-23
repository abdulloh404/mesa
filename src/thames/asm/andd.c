/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "andd.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── public entry point (IMM only) ───────────────────────── */

thames_encoded
asm_ANDD(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_num = src_r.num;
   uint32_t src_bank = src_r.bank;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   int32_t simm = (int32_t)imm;
   uint32_t cstx = (simm < -16 || simm > 15) ? 1u : 0u;
   uint32_t imm5 = imm & 0x1Fu;

   uint32_t side, opcode;
   switch (unit) {
   case THAMES_UNIT_L1:
      side = 0u;
      opcode = 0x78u;
      break;
   case THAMES_UNIT_L2:
      side = 1u;
      opcode = 0x78u;
      break;
   case THAMES_UNIT_S1:
      side = 0u;
      opcode = 0x79u;
      break;
   case THAMES_UNIT_S2:
      side = 1u;
      opcode = 0x79u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   /*
    * Field formulas:
    *   dst   = ((dst_num & 3) << 3) | (imm5 >> 3)
    *   src1  = (src_num << 1) | 1
    *   src2  = ((imm5 & 7) << 2) | (is_long_bank << 1)
    */
   uint32_t is_long = (src_bank == BANK_AL || src_bank == BANK_BL) ? 1u : 0u;

   uint32_t dst_f = ((dst_num & 3u) << 3) | (cstx << 2) | (imm5 >> 3);
   uint32_t src1_f = (src_num << 1) | 1u;
   uint32_t src2_f = ((imm5 & 7u) << 2) | (is_long << 1);

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t word = c7x_encode_andd((c7x_andd_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x2u,
      .opcode = opcode,
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = side,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   if (cstx)
      return thames_make_cstx(word, unit, (imm >> 5) & 0x7FFFFFFu);
   return (thames_encoded){word, 0, 0};
}
