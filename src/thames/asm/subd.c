/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Supports D1, L1, L2, S1, S2, M1, M2 units.

#include "subd.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── public entry point ──────────────────────────────────── */

thames_encoded
asm_SUBD(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t op_field, opcode, side;
   /* which bank counts as "special" for the src1/src2 extra bit */
   enum { SP_LONG, SP_MID, SP_D } sp_kind;
   /* A cross-path unit reads src1 from the opposite register file; the low
    * bit of src2's field flags it (the same shape as ADDD's L2X). */
   int cross = 0;

   switch (unit) {
   case THAMES_UNIT_L1:
      op_field = 0x5;
      opcode = 0x30;
      side = 0;
      sp_kind = SP_LONG;
      break;
   case THAMES_UNIT_L2:
      op_field = 0x5;
      opcode = 0x30;
      side = 1;
      sp_kind = SP_LONG;
      break;
   case THAMES_UNIT_L2X:
      op_field = 0x5;
      opcode = 0x30;
      side = 1;
      sp_kind = SP_LONG;
      cross = 1;
      break;
   case THAMES_UNIT_S1:
      op_field = 0x5;
      opcode = 0x31;
      side = 0;
      sp_kind = SP_LONG;
      break;
   case THAMES_UNIT_S2:
      op_field = 0x5;
      opcode = 0x31;
      side = 1;
      sp_kind = SP_LONG;
      break;
   case THAMES_UNIT_M1:
      op_field = 0x1;
      opcode = 0x32;
      side = 0;
      sp_kind = SP_MID;
      break;
   case THAMES_UNIT_M2:
      op_field = 0x1;
      opcode = 0x32;
      side = 1;
      sp_kind = SP_MID;
      break;
   case THAMES_UNIT_D1:
      op_field = 0xC;
      opcode = 0x2F;
      side = 0;
      sp_kind = SP_D;
      break;
   case THAMES_UNIT_D2:
      op_field = 0xC;
      opcode = 0x3F;
      side = 0;
      sp_kind = SP_D;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t src1_num = src1_r.num;
   uint32_t src2_num = src2_r.num;
   uint32_t dst_bank = dst_r.bank;
   uint32_t dst_num = dst_r.num;

   uint32_t is_sp_dst = 0u, is_sp_src1 = 0u;
   switch (sp_kind) {
   case SP_LONG:
      is_sp_dst = alu_is_long(src1_r.bank) ? 1u : 0u;
      is_sp_src1 = alu_is_long(src2_r.bank) ? 1u : 0u;
      break;
   case SP_MID:
      is_sp_dst = alu_is_mid(src1_r.bank) ? 1u : 0u;
      is_sp_src1 = alu_is_mid(src2_r.bank) ? 1u : 0u;
      break;
   case SP_D:
      is_sp_dst = (src1_r.bank == BANK_D) ? 1u : 0u;
      is_sp_src1 = (src2_r.bank == BANK_D) ? 1u : 0u;
      break;
   }

   uint32_t dst_f, src1_f, src2_f;
   if (sp_kind == SP_D) {
      dst_f = ((dst_num & 3u) << 3) | (is_sp_src1 << 2) | ((src2_num >> 3) & 1u);
      src1_f = (src1_num << 1);
      src2_f = ((src2_num & 7u) << 2) | (is_sp_dst << 1);
   } else {
      dst_f = ((dst_num & 3u) << 3) | (is_sp_src1 << 2) | ((src2_num >> 3) & 1u);
      src1_f = (src1_num << 1);
      src2_f = (src2_num << 2) | (is_sp_dst << 1);
   }
   if (cross)
      src2_f |= 1u; /* cross-path flag in src2's low bit */

   uint32_t top4 = alu_top4_from_dst(dst_bank, dst_num);
   if (top4 == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_subd((c7x_subd_fields){
                              .dst = dst_f,
                              .src1 = src1_f,
                              .src2 = src2_f,
                              .op_field = op_field,
                              .opcode = opcode,
                              .creg = (top4 >> 1) & 0x7u,
                              .z = top4 & 0x1u,
                              .side = side,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
