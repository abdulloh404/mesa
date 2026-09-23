/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_XORW_H
#define C7X_XORW_H

#include "asm_types.h"

thames_encoded asm_XORW(thames_unit unit, thames_reg src1_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue);
thames_encoded asm_XORW_REG(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r,
                            uint32_t packet_continue);

#define XORW_4(unit, src1, src2, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_XORW_REG) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)              \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define XORW_5(unit, src1, src2, dst, packet_continue)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_XORW_REG) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)              \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define XORW(...) _C7X_DISPATCH(XORW, __VA_ARGS__)
#define XORW_I_4(unit, src1, imm, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_XORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                       \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define XORW_I_5(unit, src1, imm, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_XORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                       \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define XORW_I(...) _C7X_DISPATCH(XORW_I, __VA_ARGS__)

/* Predicated XORW — CCEXT0 pred */
#define XORW_P_5(pred, unit, src1, src2, dst)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_XORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_P(9, (pred).bank) _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(0))
#define XORW_P_6(pred, unit, src1, src2, dst, packet_continue)                                                         \
   (_SLOT_BEGIN(THAMES_INSN_XORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_P(9, (pred).bank) _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(packet_continue))
#define XORW_P(...) _C7X_DISPATCH(XORW_P, __VA_ARGS__)

/* Predicated XORW immediate — CCEXT0 */
#define XORW_I_P_5(pred, unit, src1, imm, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_XORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_P(9, (pred).bank)               \
             _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(0))
#define XORW_I_P_6(pred, unit, src1, imm, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_XORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_P(9, (pred).bank)               \
             _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(packet_continue))
#define XORW_I_P(...) _C7X_DISPATCH(XORW_I_P, __VA_ARGS__)
#endif
