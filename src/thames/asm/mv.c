/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// MV encoder.

#include "mv.h"
#include "c7x_encoder.h"

static uint32_t
mv_unit_code(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
      return 0u;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      return 1u;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
      return 2u;
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      return 3u;
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M1X:
      return 4u;
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
      return 5u;
   case THAMES_UNIT_D1:
   case THAMES_UNIT_D1X:
   case THAMES_UNIT_D2:
   case THAMES_UNIT_D2X:
      return 6u;
   case THAMES_UNIT_C2:
   case THAMES_UNIT_C2X:
      return 7u;
   default:
      return 0xffffffffu;
   }
}

static int
mv_is_cross(thames_unit unit)
{
   return unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X ||
          unit == THAMES_UNIT_M1X || unit == THAMES_UNIT_M2X || unit == THAMES_UNIT_D1X || unit == THAMES_UNIT_D2X ||
          unit == THAMES_UNIT_C2X;
}

static uint32_t
mv_apply_predicate(uint32_t encoding, thames_pred pred)
{
   if (pred.bank != BANK_A) {
      return 0xffffffffu;
   }
   uint32_t code = pred.num + 1u;
   if (code > 0x7u) {
      return 0xffffffffu;
   }
   uint32_t mask = (0x7u << 21) | (1u << 20);
   return (encoding & ~mask) | (code << 21) | ((pred.neg & 0x1u) << 20);
}

thames_encoded
asm_MV(thames_unit unit, thames_reg src_r, thames_reg dst_r, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;

   /* MV .P2 — predicate register move (P-reg to P-reg).
    * Layout: base 0x0080001a, src_preg at bits[16:14],
    * dst_preg at bits[28:26]. */
   if (unit == THAMES_UNIT_P2) {
      uint32_t v = 0x0080001au;
      v |= (src_num & 0x7u) << 14;
      v |= (dst_num & 0x7u) << 26;
      if (packet_continue)
         v |= 1u;
      return (thames_encoded){v, 0};
   }

   /* MV .L2 BLn,P0 — move BL register to predicate P0.
    * Encoding: 0x00e80000 | (src_num<<14) | (side<<1) | pc.
    * Encoded for .L2 (side=1) only. */
   if (dst_bank == BANK_PRED) {
      uint32_t side = (unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_L2X) ? 1u : 0u;
      uint32_t v = 0x00e80000u | (src_num << 14) | (side << 1) | (packet_continue ? 1u : 0u);
      return (thames_encoded){v, 0};
   }

   uint32_t opcode = 0x04u;
   uint32_t low6 = 0u;
   uint32_t mid6 = 0u;
   uint32_t high6 = 0u;
   uint32_t unit_code = mv_unit_code(unit);

   if (unit_code == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t predicate = c7x_scalar_bank_hi_wide(dst_r);
   if (predicate == C7X_BANK_HI_INVALID) {
      return THAMES_ENCODING_FAIL();
   }

   /* D-bank destinations require side-1 L/S/M units and restrict
    * sources to A/B/AL on L/S (M-unit can use AM/BM). */
   if (dst_bank == BANK_D && unit != THAMES_UNIT_D1 && unit != THAMES_UNIT_D1X && unit != THAMES_UNIT_D2 &&
       unit != THAMES_UNIT_D2X) {
      int is_side1 = (unit == THAMES_UNIT_L1 || unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_S1 ||
                      unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_M1 || unit == THAMES_UNIT_M1X);
      if (!is_side1)
         return THAMES_ENCODING_FAIL();
      int is_ls =
         (unit == THAMES_UNIT_L1 || unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S1X);
      if (is_ls && (src_bank == BANK_AM || src_bank == BANK_BM || src_bank == BANK_BL))
         return THAMES_ENCODING_FAIL();
   }

   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D2 || unit == THAMES_UNIT_D1X || unit == THAMES_UNIT_D2X) {
      uint32_t eff_src = (src_bank == BANK_A || src_bank == BANK_AL || src_bank == BANK_AM) ? src_num : (src_num + 8u);
      uint32_t b17_12 = (eff_src / 4u) & 0x3Fu;
      if (src_bank == BANK_D) {
         b17_12 = (b17_12 + 6u) & 0x3Fu;
      }
      if (mv_is_cross(unit)) {
         b17_12 = (b17_12 + 2u) & 0x3Fu;
      }
      uint32_t b11_6 = (((eff_src % 4u) << 4) | 0x0Fu) & 0x3Fu;
      uint32_t b5_0 = (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D1X) ? 0x3Bu : 0x3Fu;

      high6 = b17_12;
      mid6 = b11_6;
      low6 = b5_0;
      opcode = 0x04u + ((dst_num & 0x3u) << 4);
   } else if (unit == THAMES_UNIT_L1 || unit == THAMES_UNIT_L2 || unit == THAMES_UNIT_S1 || unit == THAMES_UNIT_S2 ||
              unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S1X ||
              unit == THAMES_UNIT_S2X) {
      uint32_t src_index = src_num;
      if (src_bank == BANK_BL || src_bank == BANK_BM || src_bank == BANK_AL || src_bank == BANK_AM) {
         src_index = src_num + 32u;
      }
      uint32_t b17_12 = (src_index / 4u) + (mv_is_cross(unit) ? 4u : 0u);
      b17_12 &= 0x3Fu;
      uint32_t b11_6 = (((src_index % 4u) << 4) | 0x2u) & 0x3Fu;
      uint32_t b5_0 = 0x00u;

      high6 = b17_12;
      mid6 = b11_6;
      low6 = b5_0;
      opcode = 0x04u + ((dst_num & 0x3u) << 4);
   } else if (unit == THAMES_UNIT_C2 || unit == THAMES_UNIT_C2X) {
      uint32_t src_index = src_num;
      if (src_bank == BANK_BL || src_bank == BANK_BM || src_bank == BANK_AL || src_bank == BANK_AM) {
         src_index = src_num + 32u;
      }
      uint32_t b17_12 = src_index / 4u;
      if (mv_is_cross(unit)) {
         b17_12 += 4u;
      }
      b17_12 &= 0x3Fu;
      uint32_t b11_6 = (((src_index % 4u) << 4) | 0x4u) & 0x3Fu;
      uint32_t b5_0 = 0x00u;

      high6 = b17_12;
      mid6 = b11_6;
      low6 = b5_0;
      opcode = 0x04u + ((dst_num & 0x3u) << 4);
   } else if (unit == THAMES_UNIT_M1 || unit == THAMES_UNIT_M1X || unit == THAMES_UNIT_M2 || unit == THAMES_UNIT_M2X) {
      uint32_t src_index = src_num;
      if (src_bank == BANK_AL || src_bank == BANK_AM || src_bank == BANK_BL || src_bank == BANK_BM) {
         src_index = src_num + 32u;
      }
      uint32_t b17_12 = 0u;
      if (unit == THAMES_UNIT_M2X || unit == THAMES_UNIT_M1X) {
         b17_12 = (src_index / 4u) + 4u;
      } else {
         b17_12 = src_index / 4u;
      }
      b17_12 &= 0x3Fu;
      uint32_t b11_6 = (((src_index % 4u) << 4) | 0x2u) & 0x3Fu;
      uint32_t b5_0 = 0x00u;

      high6 = b17_12;
      mid6 = b11_6;
      low6 = b5_0;
      opcode = 0x04u + ((dst_num & 0x3u) << 4);
   } else {
      uint32_t operand_field = ((src_num & 0x3FFFFu) << 9) | ((dst_num & 0x3Fu) << 1);
      high6 = (operand_field >> 12) & 0x3Fu;
      mid6 = (operand_field >> 6) & 0x3Fu;
      low6 = operand_field & 0x3Fu;
      opcode = 0x04u;
   }

   return (thames_encoded){c7x_encode_mv((c7x_mv_fields){
                              .unknown_top4 = predicate,
                              .opcode = opcode,
                              .operand_low6 = low6,
                              .operand_mid6 = mid6,
                              .operand_high6 = high6,
                              .unit = unit_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

thames_encoded
asm_MV_P(thames_unit unit, thames_reg src_r, thames_reg dst_r, thames_pred pred, uint32_t packet_continue)
{
   uint32_t encoding = asm_MV(unit, src_r, dst_r, packet_continue).word;

   uint32_t updated = mv_apply_predicate(encoding, pred);
   if (updated == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }
   return (thames_encoded){updated, 0};
}