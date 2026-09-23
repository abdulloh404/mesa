/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "xord.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── public entry point (IMM only) ───────────────────────── */

thames_encoded
asm_XORD(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_num = src_r.num;
   uint32_t dst_num = dst_r.num;
   int32_t simm = (int32_t)imm;
   uint32_t cstx = (simm < -16 || simm > 15) ? 1u : 0u;
   uint32_t imm5 = imm & 0x1Fu;

   /* L units → 0x48, S units → 0x49 */
   uint32_t is_s =
      (unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S2X);
   uint32_t opcode = is_s ? 0x49u : 0x48u;

   /* side: 1 for B-side units (L2/L2X/S2/S2X), 0 for A-side */
   uint32_t side =
      (unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S2 || unit == THAMES_UNIT_S2X) ? 1u
                                                                                                               : 0u;

   /* bank flag for enc.src2: 0=normal, 1=cross-path, 2=long/mid */
   uint32_t is_cross =
      (unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X);
   uint32_t bank_flag = is_cross ? 1u : (alu_is_long(src_r.bank) || alu_is_mid(src_r.bank)) ? 2u : 0u;

   /* field formulas */
   uint32_t src1_f = (src_num << 1) | 1u;
   uint32_t src2_f = ((imm5 & 7u) << 2) | bank_flag;
   uint32_t dst_f = ((dst_num & 3u) << 3) | (cstx << 2) | (imm5 >> 3);

   /* creg/z from the destination register */
   uint32_t top4 = alu_top4_from_dst(dst_r.bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   uint32_t word = c7x_encode_xord((c7x_xord_fields){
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
