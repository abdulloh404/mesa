/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_B_H
#define C7X_B_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_B(thames_unit unit, int32_t offset, uint32_t predicated, thames_pred pred, uint32_t packet_continue);

#define B_2(unit, offset)                                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (offset)) _SLOT_P(2, 0) _SLOT_P(3, 0)         \
       _SLOT_P(4, 0) _SLOT_P(5, 0) _SLOT_PC(0))
#define B_3(unit, offset, packet_continue)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (offset)) _SLOT_P(2, 0) _SLOT_P(3, 0)         \
       _SLOT_P(4, 0) _SLOT_P(5, 0) _SLOT_PC(packet_continue))
#define B(...) _C7X_DISPATCH(B, __VA_ARGS__)
#define B_P_3(pred, unit, offset)                                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (offset)) _SLOT_P(2, 1)                       \
       _SLOT_P(3, (pred).bank) _SLOT_P(4, (pred).num) _SLOT_P(5, (pred).neg) _SLOT_PC(0))
#define B_P_4(pred, unit, offset, packet_continue)                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (offset)) _SLOT_P(2, 1)                       \
       _SLOT_P(3, (pred).bank) _SLOT_P(4, (pred).num) _SLOT_P(5, (pred).neg) _SLOT_PC(packet_continue))
#define B_P(...) _C7X_DISPATCH(B_P, __VA_ARGS__)
#endif
