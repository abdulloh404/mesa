/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ANDW_H
#define C7X_ANDW_H

#include "asm_types.h"

thames_encoded asm_ANDW_unit(thames_unit unit, thames_reg src1, thames_src src2, thames_reg dst,
                             uint32_t packet_continue);

#define ANDW_4(unit, src1, src2, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_ANDW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_PC(0))
#define ANDW_5(unit, src1, src2, dst, packet_continue)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_ANDW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_PC(packet_continue))
#define ANDW(...) _C7X_DISPATCH(ANDW, __VA_ARGS__)
#define ANDW_I_4(unit, src1, imm, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_ANDW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define ANDW_I_5(unit, src1, imm, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_ANDW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define ANDW_I(...) _C7X_DISPATCH(ANDW_I, __VA_ARGS__)

/* Predicated ANDW — CCEXT0 pred */
#define ANDW_P_5(pred, unit, src1, src2, dst)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_ANDW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_P(9, (pred).bank) _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(0))
#define ANDW_P_6(pred, unit, src1, src2, dst, packet_continue)                                                         \
   (_SLOT_BEGIN(THAMES_INSN_ANDW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_P(9, (pred).bank) _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(packet_continue))
#define ANDW_P(...) _C7X_DISPATCH(ANDW_P, __VA_ARGS__)

/* Predicated ANDW immediate — CCEXT0 */
#define ANDW_I_P_5(pred, unit, src1, imm, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_ANDW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_P(9, (pred).bank)               \
             _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(0))
#define ANDW_I_P_6(pred, unit, src1, imm, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_ANDW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_P(9, (pred).bank)               \
             _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(packet_continue))
#define ANDW_I_P(...) _C7X_DISPATCH(ANDW_I_P, __VA_ARGS__)
#endif
