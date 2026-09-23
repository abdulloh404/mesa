/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VST4D_H
#define C7X_VST4D_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VST4D(thames_unit unit, thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue);

#define VST4D_4(unit, src, base, offset)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VST4D) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_PC(0))
#define VST4D_5(unit, src, base, offset, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VST4D) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_PC(packet_continue))
#define VST4D(...) _C7X_DISPATCH(VST4D, __VA_ARGS__)

/* Predicated VST4D — CCEXT0 pred */
#define VST4D_P_5(pred, unit, src, base, offset)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VST4D_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg) _SLOT_PC(0))
#define VST4D_P_6(pred, unit, src, base, offset, packet_continue)                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VST4D_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)                   \
             _SLOT_PC(packet_continue))
#define VST4D_P(...) _C7X_DISPATCH(VST4D_P, __VA_ARGS__)
#endif
