/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWARCVS_H
#define C7X_HWARCVS_H

#include "asm_types.h"

thames_encoded asm_HWARCVS(thames_unit unit, thames_reg dst, uint32_t packet_continue);

#define HWARCVS_4(unit, result_select, mma, dst)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_HWARCVS) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(dst)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define HWARCVS_5(unit, result_select, mma, dst, packet_continue)                                                      \
   (_SLOT_BEGIN(THAMES_INSN_HWARCVS) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(dst)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(packet_continue))
#define HWARCVS(...) _C7X_DISPATCH(HWARCVS, __VA_ARGS__)

/* Predicated form: the predicate rides the CCEXT1 word the .M2 unit uses. */
#define HWARCVS_P_5(pred, unit, result_select, mma, dst)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_HWARCVS_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(dst)).bank)         \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).num) _SLOT_P(3, (pred).bank) _SLOT_P(4, (pred).num) _SLOT_P(5, (pred).neg)   \
          _SLOT_PC(0))
#define HWARCVS_P_6(pred, unit, result_select, mma, dst, packet_continue)                                              \
   (_SLOT_BEGIN(THAMES_INSN_HWARCVS_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(dst)).bank)         \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).num) _SLOT_P(3, (pred).bank) _SLOT_P(4, (pred).num) _SLOT_P(5, (pred).neg)   \
          _SLOT_PC(packet_continue))
#define HWARCVS_P(...) _C7X_DISPATCH(HWARCVS_P, __VA_ARGS__)
#endif
