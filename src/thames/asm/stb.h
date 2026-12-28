/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_STB_H
#define C7X_STB_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_STB(thames_unit unit, thames_reg src_r, thames_reg base_r, uint32_t offset, uint32_t postinc,
                       uint32_t predicated, uint32_t pred_reg, uint32_t pred_neg, uint32_t packet_continue);

#define STB_4(unit, src, base, offset)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_STB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define STB_5(unit, src, base, offset, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_STB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define STB(...) _C7X_DISPATCH(STB, __VA_ARGS__)
#define STB_P_5(pred, unit, src, base, offset)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_STB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 1) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define STB_P_6(pred, unit, src, base, offset, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_STB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 1) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)               \
             _SLOT_PC(packet_continue))
#define STB_P(...) _C7X_DISPATCH(STB_P, __VA_ARGS__)
#define STB_PI_4(unit, src, base, offset)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_STB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define STB_PI_5(unit, src, base, offset, packet_continue)                                                             \
   (_SLOT_BEGIN(THAMES_INSN_STB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define STB_PI(...) _C7X_DISPATCH(STB_PI, __VA_ARGS__)
#define STB_PI_P_5(pred, unit, src, base, offset)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_STB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, 1) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define STB_PI_P_6(pred, unit, src, base, offset, packet_continue)                                                     \
   (_SLOT_BEGIN(THAMES_INSN_STB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, 1) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)               \
             _SLOT_PC(packet_continue))
#define STB_PI_P(...) _C7X_DISPATCH(STB_PI_P, __VA_ARGS__)

/* Register D-offset: STB_DR(unit, src, base, dreg) */
thames_encoded asm_STB_DR(thames_unit unit, thames_reg src_r, thames_reg base_r, uint32_t index_D_num,
                          uint32_t packet_continue);
#define STB_DR_4(unit, src, base, dreg)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_STB_DR) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (THAMES_REG_##dreg).num) _SLOT_PC(0))
#define STB_DR_5(unit, src, base, dreg, pc)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_STB_DR) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (THAMES_REG_##dreg).num) _SLOT_PC(pc))
#define STB_DR(...) _C7X_DISPATCH(STB_DR, __VA_ARGS__)
#endif
