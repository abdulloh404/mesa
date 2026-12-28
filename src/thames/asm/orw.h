/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ORW_H
#define C7X_ORW_H

#include "asm_types.h"

thames_encoded asm_ORW_unit(thames_unit unit, thames_reg src1, thames_src src2, thames_reg dst,
                            uint32_t packet_continue);

#define ORW_4(unit, src1, src2, dst)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_ORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_PC(0))
#define ORW_5(unit, src1, src2, dst, packet_continue)                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_ORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_PC(packet_continue))
#define ORW(...) _C7X_DISPATCH(ORW, __VA_ARGS__)
#define ORW_I_4(unit, src1, imm, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_ORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define ORW_I_5(unit, src1, imm, dst, packet_continue)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_ORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define ORW_I(...) _C7X_DISPATCH(ORW_I, __VA_ARGS__)

/* Predicated ORW — CCEXT0 pred */
#define ORW_P_5(pred, unit, src1, src2, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_ORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_P(9, (pred).bank) _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(0))
#define ORW_P_6(pred, unit, src1, src2, dst, packet_continue)                                                          \
   (_SLOT_BEGIN(THAMES_INSN_ORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##src2).bank)            \
          _SLOT_P(6, (THAMES_REG_##src2).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)   \
             _SLOT_P(9, (pred).bank) _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(packet_continue))
#define ORW_P(...) _C7X_DISPATCH(ORW_P, __VA_ARGS__)

/* Predicated ORW immediate — CCEXT0 */
#define ORW_I_P_5(pred, unit, src1, imm, dst)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_ORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_P(9, (pred).bank)               \
             _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(0))
#define ORW_I_P_6(pred, unit, src1, imm, dst, packet_continue)                                                         \
   (_SLOT_BEGIN(THAMES_INSN_ORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, 1) _SLOT_P(4, (imm)) _SLOT_P(5, 0) _SLOT_P(6, 0)                 \
          _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num) _SLOT_P(9, (pred).bank)               \
             _SLOT_P(10, (pred).num) _SLOT_P(11, (pred).neg) _SLOT_PC(packet_continue))
#define ORW_I_P(...) _C7X_DISPATCH(ORW_I_P, __VA_ARGS__)
#endif
