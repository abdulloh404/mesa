/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

/* Shared helpers for shift-family assembler files (SHLW, SHRUW).
 *
 * The L/S-unit code mapping and cross-path source encoding
 * are identical across shift instructions.
 */

#ifndef SHIFT_COMMON_H
#define SHIFT_COMMON_H

#include "asm_types.h"

/* ── unit code (L/S shift units) ─────────────────────────── */

static inline uint32_t
shift_unit_code(uint32_t unit)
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
   default:
      return 0xffffffffu;
   }
}

/* ── source field (cross → +16) ──────────────────────────── */

static inline uint32_t
shift_src_field(uint32_t unit, uint32_t num)
{
   return num +
          ((unit == THAMES_UNIT_L1X || unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_S1X || unit == THAMES_UNIT_S2X)
              ? 16u
              : 0u);
}

#endif /* SHIFT_COMMON_H */
