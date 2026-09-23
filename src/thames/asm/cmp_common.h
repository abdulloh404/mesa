/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

/* Shared helpers for the compare-family assembler files that include this
 * header.  dst_field and dst_hi encoding is identical across all of them.
 */

#ifndef CMP_COMMON_H
#define CMP_COMMON_H

#include "asm_types.h"

/* ── dst field: AL/BL/D → +16 offset ────────────────────── */

static inline uint32_t
cmp_dst_field(uint32_t bank, uint32_t num)
{
   /* AL/BL/D take a 16-wide slot above the base file; num above 15 overruns
    * it and collides with the next bank's range. */
   if (num > 15u)
      return THAMES_ENCODING_FAIL_WORD();
   if (bank == BANK_AL || bank == BANK_BL || bank == BANK_D) {
      return 16u + num;
   }
   return num;
}

/* ── dst_hi flag: AL/BL/AM → 1 ──────────────────────────── */

static inline uint32_t
cmp_dst_hi(uint32_t bank)
{
   return (bank == BANK_AL || bank == BANK_BL || bank == BANK_AM || bank == BANK_BM) ? 1u : 0u;
}

#endif /* CMP_COMMON_H */
