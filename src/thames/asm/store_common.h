/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

/* Shared helpers for store-family assembler files (STB, STW, STD).
 *
 * All D-unit stores share the same field layout:
 *   top4  = (src_num >> 2) | (is_B_src << 2) | (is_D_src << 3)
 *   opcode = (offset_scaled >> 2) | ((src_num & 3) << 4)
 *   high6  = (base_num >> 1) | (is_D_base << 3) | ((offset_scaled & 3) << 4)
 *   mid6   = 1 | ((base_num & 1) << 5)
 *   low6   = mnemonic-specific constant
 *   unit   = side code (D1/D1X → 0, D2/D2X → 1)
 *
 * Where offset_scaled = offset / element_size (8 for STD, 4 for STW, 1 for STB).
 */

#ifndef STORE_COMMON_H
#define STORE_COMMON_H

#include <stdbool.h>

#include "asm_types.h"

/* ── D-unit code (D1/D1X → 0, D2/D2X → 1) ──────────────── */

static inline uint32_t
st_unit_code(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_D1:
   case THAMES_UNIT_D1X:
      return 0u;
   case THAMES_UNIT_D2:
   case THAMES_UNIT_D2X:
      return 1u;
   default:
      return 0xffffffffu;
   }
}

/* ── Source bank the assembler accepts for the unit ───────── */

/* The assembler accepts an A- or D-file source on .D1, a B-file
 * source on .D1X and .D2, and an A-file source on .D2X, and nothing
 * else.  A D-file source on the D2 side has no encoding at all: the
 * word the field layout yields is dropped by the hardware without
 * a fault. */
static inline bool
st_src_bank_allowed(thames_unit unit, uint32_t bank)
{
   switch (unit) {
   case THAMES_UNIT_D1:
      return bank == BANK_A || bank == BANK_D;
   case THAMES_UNIT_D1X:
   case THAMES_UNIT_D2:
      return bank == BANK_B;
   case THAMES_UNIT_D2X:
      return bank == BANK_A;
   default:
      return false;
   }
}

/* ── Source register → top4 predicate field ───────────────── */

static inline uint32_t
st_predicate_from_src(uint32_t bank, uint32_t num)
{
   return (num >> 2) | ((bank == BANK_B) << 2) | ((bank == BANK_D) << 3);
}

#endif /* STORE_COMMON_H */
