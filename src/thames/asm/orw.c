/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "orw.h"
#include "alu_bool_common.h"
#include "c7x_encoder.h"

/* ── immediate-only unit code ────────────────────────────── */

static uint32_t
orw_imm_unit_code(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
      return 0x0u;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      return 0x1u;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
      return 0x2u;
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      return 0x3u;
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M1X:
      return 0x4u;
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
      return 0x5u;
   case THAMES_UNIT_C2:
      return 0x7u;
   default:
      return 0u;
   }
}

/* ── op_bit3 computation (unit-dependent) ────────────────── */
/* ── formula-based immediate encoding ────────────────────── */

static uint32_t
orw_formula_imm(thames_unit unit, uint32_t src1_bank, uint32_t src1_num, uint64_t imm_value, uint32_t dst_bank,
                uint32_t dst_num, uint32_t packet_continue)
{
   uint32_t imm8 = (uint32_t)(imm_value & 0xFFu);

   /* low6: instruction-type constant */
   uint32_t low6;
   if (unit == THAMES_UNIT_M1 || unit == THAMES_UNIT_M2)
      low6 = 0x14u;
   else if (unit == THAMES_UNIT_C2)
      low6 = 0x24u;
   else /* L1, L2, S1, S2 */
      low6 = 0x04u;

   /* mid6: src1 group within 4-register slot */
   uint32_t mid_const = (unit == THAMES_UNIT_C2) ? 0x4u : 0x1u;
   uint32_t mid6 = ((src1_num % 4u) << 4) | mid_const;

   /* high_low4: src1 group offset + bank flag */
   uint32_t high_low4;
   if (alu_is_cross(unit))
      high_low4 = (src1_num / 4u) | 4u;
   else if (unit == THAMES_UNIT_M1 || unit == THAMES_UNIT_M2 || unit == THAMES_UNIT_C2)
      high_low4 = (src1_num / 4u) + (alu_is_mid(src1_bank) ? 8u : 0u);
   else /* L1, L2, S1, S2 */
      high_low4 = (src1_num / 4u) + (alu_is_long(src1_bank) ? 8u : 0u);

   uint32_t high6 = ((imm8 & 0x3u) << 4) | high_low4;
   uint32_t uc = orw_imm_unit_code(unit);
   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   /* op_bit3 = CSTX flag: 1 when immediate is outside signed 5-bit range [-16,+15]. */
   int64_t simm = (int64_t)imm_value;
   uint32_t op_bit3 = (simm < -16 || simm > 15) ? 1u : 0u;
   uint32_t opcode = ((dst_num % 4u) << 4) | (op_bit3 << 3) | ((imm8 >> 2) & 0x7u);

   return c7x_encode_orw_reg((c7x_orw_reg_fields){
      .unknown_top4 = top4,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = uc,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

/* ── public entry point ──────────────────────────────────── */

thames_encoded
asm_ORW_unit(thames_unit unit, thames_reg src1, thames_src src2, thames_reg dst, uint32_t packet_continue)
{
   /* ── immediate path ────────────────────────────────────── */
   if (src2.is_imm) {
      uint32_t word = orw_formula_imm(unit, src1.bank, src1.num, src2.imm, dst.bank, dst.num, packet_continue);
      if (src2.imm < -16 || src2.imm > 15)
         return thames_make_cstx(word, unit, (uint32_t)((uint64_t)src2.imm >> 5) & 0x7FFFFFFu);
      return (thames_encoded){word, 0, 0};
   }

   /* ── register-register path (shared formula, low6=0x33/0x34) ── */
   alu_bool_reg_fields f = alu_bool_compute_reg(unit, src1, src2.reg, dst, 0x33u, 0x34u, packet_continue);

   if (f.unit == 0xffu || f.top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_orw_reg((c7x_orw_reg_fields){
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
