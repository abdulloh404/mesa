/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_STKW_H
#define C7X_STKW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_STKW(thames_unit unit, uint32_t imm, thames_reg base_r, uint32_t offset, uint32_t predicated,
                        uint32_t pred_reg, uint32_t pred_neg, uint32_t packet_continue);

#define STKW_4(unit, imm, base, offset)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_STKW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                     \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_P(5, 0)     \
          _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_PC(0))
#define STKW_5(unit, imm, base, offset, packet_continue)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_STKW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                     \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_P(5, 0)     \
          _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_PC(packet_continue))
#define STKW(...) _C7X_DISPATCH(STKW, __VA_ARGS__)
#define STKW_P_5(pred, unit, imm, base, offset)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_STKW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                     \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_P(5, 1)     \
          _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(0))
#define STKW_P_6(pred, unit, imm, base, offset, packet_continue)                                                       \
   (_SLOT_BEGIN(THAMES_INSN_STKW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                     \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_P(5, 1)     \
          _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define STKW_P(...) _C7X_DISPATCH(STKW_P, __VA_ARGS__)
#endif
