/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// MVC encoder.

#include "mvc.h"
#include "c7x_encoder.h"

static uint32_t
mvc_unit_code(uint32_t unit)
{
   switch (unit) {
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
      return 2u;
   case THAMES_UNIT_C2:
      return 7u;
   default:
      return 0xffffffffu;
   }
}

static uint32_t
mvc_predicate_from_operands(uint32_t unit, thames_reg src, thames_reg dst)
{
   if (unit == THAMES_UNIT_C2) {
      /* VB/VBM → CUCR: predicate = CUCR≥4; CUCR → VB/VBM: predicate = 0 */
      if (dst.bank == BANK_CUCR && dst.num >= 4u) {
         return 1u;
      }
      return 0u;
   }
   if (unit == THAMES_UNIT_S1) {
      if (src.bank == BANK_TSC && (dst.bank == BANK_A || dst.bank == BANK_D)) {
         return ((dst.bank == BANK_D) ? 4u : 0u) + (dst.num >> 2);
      }
      if (src.bank == BANK_RP && dst.bank == BANK_A) {
         return dst.num >> 2;
      }
      if (src.bank == BANK_AL && dst.bank == BANK_ECR) {
         return 3u; /* top4=3 for AL→ECR */
      }
      return 0u;
   }
   if (unit == THAMES_UNIT_S1X) {
      if (dst.bank == BANK_ECR) {
         return 3u;
      }
      return 0u;
   }
   return 0u;
}

thames_encoded
asm_MVC(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   uint32_t unit_code = mvc_unit_code(unit);
   if (unit_code == 0xffffffffu) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t opcode = 0u;
   uint32_t low6 = 0u;
   uint32_t mid6 = 0u;
   uint32_t high6 = 0u;
   uint32_t predicate = mvc_predicate_from_operands(unit, src, dst);

   if (unit == THAMES_UNIT_S1) {
      if (src.bank == BANK_TSC && (dst.bank == BANK_A || dst.bank == BANK_D)) {
         opcode = (dst.num & 3u) << 4;
         high6 = 0u;
         mid6 = 58u;
         low6 = 0x04u;
      } else if (src.bank == BANK_RP && dst.bank == BANK_A) {
         opcode = (dst.num & 3u) << 4;
         high6 = 1u;
         mid6 = 26u;
         low6 = 0x04u;
      } else if (src.bank == BANK_A && dst.bank == BANK_RP) {
         opcode = 0x01u;
         high6 = 16u | (src.num >> 2);
         mid6 = 10u | ((src.num & 3u) << 4);
         low6 = 0x00u;
      } else if (src.bank == BANK_AL && dst.bank == BANK_ECR) {
         /* MVC .S1 ALn,ECRm: opcode encodes ECR number */
         opcode = (dst.num >> 2u) & 0x3Fu;
         high6 = 24u + (src.num >> 2u);
         mid6 = 0x0Au + ((src.num & 3u) << 4u);
         low6 = 0x00u;
      } else {
         return THAMES_ENCODING_FAIL();
      }
   } else if (unit == THAMES_UNIT_S1X) {
      if (src.bank != BANK_B || dst.bank != BANK_ECR) {
         return THAMES_ENCODING_FAIL();
      }
      opcode = (dst.num >> 2u) & 0x3Fu; /* ECR number → same formula as S1 */
      mid6 = 0x0Au + ((src.num & 0x3u) << 4);
      high6 = 20u + (src.num >> 2);
      low6 = 0x00u;
   } else if (unit == THAMES_UNIT_C2) {
      if ((src.bank == BANK_VB || src.bank == BANK_VBM) && dst.bank == BANK_CUCR) {
         if (src.num > 3u)
            return THAMES_ENCODING_FAIL();
         high6 = (src.bank == BANK_VB) ? 16u : 24u;
         high6 |= (src.num >> 2) & 0x3u;
         mid6 = (src.num & 0x3u) << 4;
         low6 = 0x08u;
         opcode = 0x04u + ((dst.num & 0x3u) << 4);
      } else if (src.bank == BANK_CUCR && (dst.bank == BANK_VB || dst.bank == BANK_VBM)) {
         /* CUCR→VB: top4 has dst upper bits; CUCR→VBM: top4=8 */
         predicate = (dst.bank == BANK_VBM) ? 8u : ((dst.num >> 2) & 0x3u);
         high6 = 16u | (src.num >> 2);
         mid6 = (src.num & 0x3u) << 4;
         low6 = 0x0Cu;
         opcode = 0x04u + ((dst.num & 0x3u) << 4);
      } else if (src.bank == BANK_CUCR && dst.bank == BANK_CUCR) {
         /* CUCR→CUCR: same register encoding as CUCR→VB but low6=0x02 */
         high6 = 16u | (src.num >> 2);
         mid6 = (src.num & 0x3u) << 4;
         low6 = 0x02u;
         opcode = 0x04u + ((dst.num & 0x3u) << 4);
      } else {
         return THAMES_ENCODING_FAIL();
      }
   } else {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_mvc((c7x_mvc_fields){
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