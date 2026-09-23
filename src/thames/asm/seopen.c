/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "seopen.h"
#include "c7x_encoder.h"

thames_encoded
asm_SEOPEN(thames_unit unit, thames_reg addr_reg, uint32_t immediate, thames_reg cucr_pair, uint32_t pred_not_a1)
{
   /* Address register encoding: bits[19:14] = bank_base | reg_num
    *   A-bank:  bank_base = 0x10
    *   BM-bank: bank_base = 0x20
    *   B-bank:  bank_base = 0x00
    * Instruction immediate: bit20.
    * CUCR pair index: bits[28:27], derived from cucr_pair.num:
    *   0x12 = CUCR1:CUCR0 → index 0
    *   0x11 = CUCR3:CUCR2 → index 1
    *   0x21 = CUCR5:CUCR4 → index 2
    *   0x32 = CUCR7:CUCR6 → index 3
    * Predicate: bit0. */
   uint32_t bank_base;
   if (addr_reg.bank == BANK_A)
      bank_base = 0x10u;
   else if (addr_reg.bank == BANK_BM)
      bank_base = 0x20u;
   else if (addr_reg.bank == BANK_B)
      bank_base = 0x00u;
   else
      return THAMES_ENCODING_FAIL();
   /* addr_code ORs the number into bank_base, so a number reaching the
    * bank_base bit (bit 4 for A, and any B number 16-31 reaching A's bit)
    * aliases onto another bank's register. */
   if (addr_reg.num > 15u)
      return THAMES_ENCODING_FAIL();
   uint32_t addr_code = bank_base | addr_reg.num;

   uint32_t cucr_idx;
   switch (cucr_pair.num) {
   case 0x12u:
      cucr_idx = 0u;
      break; /* CUCR1:CUCR0 */
   case 0x11u:
      cucr_idx = 1u;
      break; /* CUCR3:CUCR2 */
   case 0x21u:
      cucr_idx = 2u;
      break; /* CUCR5:CUCR4 */
   case 0x32u:
      cucr_idx = 3u;
      break; /* CUCR7:CUCR6 */
   default:
      /* An unrecognized pair would otherwise silently default to pair 0. */
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_seopen((c7x_seopen_fields){.cucr_idx = cucr_idx,
                                                                 .immediate = immediate & 1u,
                                                                 .addr_code = addr_code,
                                                                 .packet_continue = pred_not_a1 ? 1u : 0u}),
                           0};
}
