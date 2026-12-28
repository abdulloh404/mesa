/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

/* Shared helpers for ALU-family assembler files.
 *
 * The bank classification and the top4-from-dst mapping are the ones in
 * asm_types.h restricted to the scalar files, which is all an ALU
 * destination reaches.
 */

#ifndef ASM_COMMON_H
#define ASM_COMMON_H

#include "asm_types.h"

/* ── bank helpers ─────────────────────────────────────────── */

static inline int
alu_is_long(uint32_t bank)
{
   return bank == BANK_AL || bank == BANK_BL;
}

static inline int
alu_is_mid(uint32_t bank)
{
   return bank == BANK_AM || bank == BANK_BM;
}

static inline int
alu_is_d_bank(uint32_t bank)
{
   return bank == BANK_D;
}

/* ── top4 from the destination register ─────────────────── */

/* Returns C7X_BANK_HI_INVALID for a bank or number the nibble cannot name;
 * every caller checks for it. */
static inline uint32_t
alu_top4_from_dst(uint32_t bank, uint32_t num)
{
   return c7x_scalar_bank_hi_wide((thames_reg){bank, num});
}

/* A .D-unit ALU write reaches the A-side scalar files only.  Its
 * destination-bank nibble is shared with the A-side encoding (it is emitted
 * with side = 0), so a B-side bank -- B, BL or BM -- would silently spell the
 * A-side register the same nibble names there (BM3 encodes AM3), a value the
 * stream never receives and the part hangs on.  A D-unit ALU op must refuse a
 * B-side destination rather than encode the wrong file; the L, S and M units
 * reach BM through their cross path and carry no such restriction. */
static inline int
alu_d_unit_dst_reachable(uint32_t bank)
{
   return bank != BANK_B && bank != BANK_BL && bank != BANK_BM;
}

#endif /* ASM_COMMON_H */
