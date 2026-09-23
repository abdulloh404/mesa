/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VST2D_H
#define C7X_VST2D_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VST2D(thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue);

#define VST2D_4(unit, src, base, offset)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VST2D) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)              \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(0))
#define VST2D_5(unit, src, base, offset, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VST2D) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)              \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(pc))
#define VST2D(...) _C7X_DISPATCH(VST2D, __VA_ARGS__)

/* Predicated form: the predicate rides the packet CCEXT header; the word is
 * otherwise the plain VST2D.  p[0:1]=src, p[2:3]=base, p[4]=offset, p[5:7]=pred.
 * The functional unit (.D2) is resolved by thames_slot_unit, since params[0] is
 * the source bank, not a unit. */
#define VST2D_P_5(pred, unit, src, base, offset)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VST2D_P) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)            \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset))                   \
          _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(0))
#define VST2D_P_6(pred, unit, src, base, offset, pc)                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_VST2D_P) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)            \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset))                   \
          _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(pc))
#define VST2D_P(...) _C7X_DISPATCH(VST2D_P, __VA_ARGS__)
#endif
