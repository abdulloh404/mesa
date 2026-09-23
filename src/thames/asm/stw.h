/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_STW_H
#define C7X_STW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_STW(thames_unit unit, thames_reg src_r, thames_reg base_r, uint32_t offset, uint32_t predicated,
                       uint32_t pred_reg, uint32_t pred_neg, uint32_t packet_continue);

#define STW_4(unit, src, base, offset)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_STW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_PC(0))
#define STW_5(unit, src, base, offset, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_STW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_PC(packet_continue))
#define STW(...) _C7X_DISPATCH(STW, __VA_ARGS__)
#define STW_P_5(pred, unit, src, base, offset)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_STW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg) _SLOT_PC(0))
#define STW_P_6(pred, unit, src, base, offset, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_STW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg) _SLOT_PC(packet_continue))
#define STW_P(...) _C7X_DISPATCH(STW_P, __VA_ARGS__)
#endif
