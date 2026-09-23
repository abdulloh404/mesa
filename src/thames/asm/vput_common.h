/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VPUT_COMMON_H
#define C7X_VPUT_COMMON_H

#include <stdint.h>

#include "asm_types.h"

/* VPUT destinations use thames_reg with BANK_VB / BANK_CUCR.
 * Callers write VB6, CUCR0 etc. — these token-paste to THAMES_REG_VB6,
 * THAMES_REG_CUCR0 which are thames_reg structs in asm_types.h. */

/* ── source field: bank → base + num ─────────────────────── */

static inline uint32_t
vput_src_field(uint32_t bank, uint32_t num)
{
   switch (bank) {
   case BANK_B:
      return num;
   case BANK_A:
      return 16u + num;
   case BANK_BM:
      return 32u + num;
   default:
      return 0xffffffffu;
   }
}

#endif
