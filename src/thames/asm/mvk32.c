/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// MVK32 encoder.

#include "mvk32.h"
#include "c7x_encoder.h"

static uint32_t
mvk32_unit_code(uint32_t unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
      return 0u;
   case THAMES_UNIT_L2:
      return 1u;
   case THAMES_UNIT_S1:
      return 2u;
   case THAMES_UNIT_S2:
      return 3u;
   default:
      return 0xffffffffu;
   }
}

thames_encoded
asm_MVK32(thames_unit unit, int64_t imm, thames_reg dst_r, uint32_t predicated, thames_pred pred,
          uint32_t packet_continue)
{
   uint32_t dst_num = dst_r.num;

   uint32_t unit_code = mvk32_unit_code(unit);
   if (unit_code == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t predicate = c7x_scalar_bank_hi_wide(dst_r);
   if (predicate == C7X_BANK_HI_INVALID) {
      return THAMES_ENCODING_FAIL();
   }
   int64_t imm_signed = imm;

   /* Real opcode and operand value depend on the immediate range.
    *
    * 10-bit path (signed -512..+511):
    *   Encodes a 10-bit two's-complement value.  The lower 8 bits go
    *   into the operand field and the upper 2 bits become opc[1:0]:
    *     opc 0x00 :   0..255   (bit9=0, bit8=0)
    *     opc 0x01 : 256..511   (bit9=0, bit8=1)
    *     opc 0x02 : -512..-257 (bit9=1, bit8=0)
    *     opc 0x03 : -256..-1   (bit9=1, bit8=1)
    *
    * Wider path (outside ±512):
    *   Uses opc 0x0C.  Only the low 5 bits of the immediate are
    *   placed in the operand field; the upper bits live in a CSTX0
    *   constant-extension word emitted before this instruction.
    */
   uint32_t real_opcode;
   uint32_t val;

   if (imm_signed >= -512 && imm_signed < 512) {
      /* 10-bit path */
      uint32_t val10 = (uint32_t)(imm_signed & 0x3FFu);
      real_opcode = (val10 >> 8) & 3u;
      val = val10 & 0xFFu;
   } else {
      /* Wider path */
      real_opcode = 0x0Cu;
      val = (uint32_t)(imm_signed & 0x1Fu);
   }

   uint32_t operand_field = 0x188u + (val << 10);
   uint32_t low6 = operand_field & 0x3Fu;
   uint32_t mid6 = (operand_field >> 6) & 0x3Fu;
   uint32_t high6 = (operand_field >> 12) & 0x3Fu;

   /* Instruction-level predication for the wider path only.
    * The 10-bit path (opcodes 0x00-0x03) uses high6 bits for the
    * immediate value, so predication is header-level there.
    * For the wider path (opcode 0x0c):
    *   [A0]:  high6 |= 0x20
    *   [!A1]: opcode += 1, high6 |= 0x10
    *   [A1], [!A0]: unknown, treat as header-level
    */
   if (predicated && real_opcode == 0x0Cu) {
      if (pred.bank != BANK_A)
         return THAMES_ENCODING_FAIL();
      if (pred.num == 0u && !pred.neg) {
         /* [A0] */
         high6 |= 0x20u;
      } else if (pred.num == 0u && pred.neg) {
         /* [!A0] */
         high6 |= 0x30u;
      } else if (pred.num == 1u && pred.neg) {
         /* [!A1] */
         real_opcode += 1u;
         high6 |= 0x10u;
      }
      /* [A1] and others: no instruction-level change (header-level) */
   }

   /* bits 22-25 = real opcode, bits 26-27 = dst_num & 3 */
   uint32_t opcode = real_opcode | ((dst_num & 3u) << 4);

   uint32_t word = c7x_encode_mvk32((c7x_mvk32_fields){
      .unknown_top4 = predicate,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   thames_encoded result;
   if (real_opcode == 0x0Cu)
      result = thames_make_cstx(word, unit, ((uint32_t)(imm_signed & 0xFFFFFFFFu)) >> 5);
   else
      result = (thames_encoded){word, 0, 0};

   /* The 10-bit path spends its high6 bits on the immediate, so a predicate
    * rides the CCEXT header for the unit instead of the instruction word. */
   if (predicated && real_opcode != 0x0Cu)
      result.ccext_pred = thames_ccext_nibble(pred);

   return result;
}