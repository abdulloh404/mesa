/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

/* Shared helpers for load-family assembler files (LDB, LDUB, LDUW).
 *
 * The dst_field bank-to-base mapping is identical across
 * basic load instructions.
 */

#ifndef LOAD_COMMON_H
#define LOAD_COMMON_H

#include "asm_types.h"

/* ── dst field: bank → base + num<<2 ─────────────────────── */

static inline uint32_t
ld_dst_field(uint32_t bank, uint32_t num)
{
   uint32_t base;
   uint32_t max_num;
   switch (bank) {
   /* A/B/D bases are 0x40 apart, so num<<2 has room for num 0-15. */
   case BANK_A:
      base = 0x00u;
      max_num = 15u;
      break;
   case BANK_B:
      base = 0x40u;
      max_num = 15u;
      break;
   case BANK_D:
      base = 0x80u;
      max_num = 15u;
      break;
   /* AL/BL/AM/BM bases are only 0x10 apart, so num<<2 must stay under 0x10
    * (num 0-3) or it overruns into the next bank's slot. */
   case BANK_AL:
      base = 0xC0u;
      max_num = 3u;
      break;
   case BANK_BL:
      base = 0xD0u;
      max_num = 3u;
      break;
   case BANK_AM:
      base = 0xE0u;
      max_num = 3u;
      break;
   case BANK_BM:
      base = 0xF0u;
      max_num = 3u;
      break;
   default:
      return 0xFFFFFFFFu;
   }
   if (num > max_num)
      return 0xFFFFFFFFu;
   return base + (num << 2);
}

#endif /* LOAD_COMMON_H */
