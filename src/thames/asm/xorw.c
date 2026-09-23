/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "xorw.h"
#include "alu_bool_common.h"
#include "c7x_encoder.h"

/* ── formula-based register-register encoding ────────────── */

thames_encoded
asm_XORW_REG(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
{
   alu_bool_reg_fields f = alu_bool_compute_reg(unit, src1_r, src2_r, dst_r, 0x3Bu, 0x30u, packet_continue);

   if (f.unit == 0xffu || f.top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_xorw_reg((c7x_xorw_reg_fields){
                              .unknown_top4 = f.top4,
                              .opcode = f.opcode,
                              .operand_low6 = f.low6,
                              .operand_mid6 = f.mid6,
                              .operand_high6 = f.high6,
                              .unit = f.unit,
                              .packet_continue = f.packet_continue,
                           }),
                           0};
}

/* ── formula-based immediate encoding ────────────────────── */

static uint32_t
xorw_imm_opcode(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L2:
      return 0x00u;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S2:
      return 0x01u;
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M2:
      return 0x42u;
   default:
      return 0x00u;
   }
}

static uint32_t
xorw_imm_side(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L2:
   case THAMES_UNIT_S2:
   case THAMES_UNIT_M2:
      return 1u;
   default:
      return 0u;
   }
}

thames_encoded
asm_XORW(thames_unit unit, thames_reg src1_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src1_num = src1_r.num;
   uint32_t dst_num = dst_r.num;
   int32_t simm = (int32_t)imm;
   uint32_t cstx = (simm < -16 || simm > 15) ? 1u : 0u;
   uint32_t imm5 = imm & 0x1fu;

   /* src2 field: bank flag (bit1) + immediate bits [2:0] in [4:2] */
   uint32_t bank_flag = (alu_is_long(src1_r.bank) || alu_is_mid(src1_r.bank)) ? 2u : 0u;
   uint32_t src2_f = ((imm5 & 7u) << 2) | bank_flag;

   /* src1 field: the source register number */
   uint32_t src1_f = src1_num << 1;

   /* dst field: destination register + CSTX flag + immediate bits [4:3] */
   uint32_t dst_f = ((dst_num & 3u) << 3) | (cstx << 2) | (imm5 >> 3);

   /* creg/z from the destination register */
   uint32_t top4 = alu_top4_from_dst(dst_r.bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t word = c7x_encode_xorw((c7x_xorw_fields){
      .dst = dst_f,
      .src1 = src1_f,
      .src2 = src2_f,
      .op_field = 0x2u,
      .opcode = xorw_imm_opcode(unit),
      .creg = (top4 >> 1) & 0x7u,
      .z = top4 & 0x1u,
      .side = xorw_imm_side(unit),
      .packet_continue = packet_continue ? 1u : 0u,
   });
   if (cstx)
      return thames_make_cstx(word, unit, (imm >> 5) & 0x7FFFFFFu);
   return (thames_encoded){word, 0, 0};
}
