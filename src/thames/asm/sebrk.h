/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SEBRK_H
#define C7X_SEBRK_H

#include <stdint.h>
#include "asm_types.h"

/*
 * SEBRK — Break streaming engine generator.
 *
 * SEBRK .M2 level, se_index
 *   base = 0x0000020a  (M2 unit constant; se_index=0)
 *   level at bits[16:14]  (3-bit)
 *   pc at bit[0]
 *
 * SEBRK .D2 level, se_index
 *   base = 0x02000412  (D2 unit constant; se_index=0)
 *   level at bits[17:15]  (3-bit)
 *   pc at bit[0]
 *
 * se_index is not encoded: only stream engine 0 is supported.
 */

thames_encoded asm_SEBRK(thames_unit unit, uint32_t level, uint32_t se_index, uint32_t packet_continue);

/* SEBRK unit,level,se_index */
#define SEBRK_3(unit, level, se)                                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_SEBRK) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (level)) _SLOT_P(2, (se)) _SLOT_PC(0))
#define SEBRK_4(unit, level, se, pc)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_SEBRK) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (level)) _SLOT_P(2, (se)) _SLOT_PC(pc))
#define SEBRK(...) _C7X_DISPATCH(SEBRK, __VA_ARGS__)

/* Predicated SEBRK: the predicate rides the packet CCEXT word for the unit,
 * not the instruction word.
 * SEBRK_P(pred, unit, level, se_index)
 * SEBRK_P(pred, unit, level, se_index, pc) */
#define SEBRK_P_4(pred, unit, level, se)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_SEBRK_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (level)) _SLOT_P(2, (se))               \
       _SLOT_P(3, (pred).bank) _SLOT_P(4, (pred).num) _SLOT_P(5, (pred).neg) _SLOT_PC(0))
#define SEBRK_P_5(pred, unit, level, se, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_SEBRK_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (level)) _SLOT_P(2, (se))               \
       _SLOT_P(3, (pred).bank) _SLOT_P(4, (pred).num) _SLOT_P(5, (pred).neg) _SLOT_PC(pc))
#define SEBRK_P(...) _C7X_DISPATCH(SEBRK_P, __VA_ARGS__)

#endif /* C7X_SEBRK_H */
