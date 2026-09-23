/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SHRD_H
#define C7X_SHRD_H

#include "asm_types.h"

thames_encoded asm_SHRD(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r,
                        uint32_t packet_continue);

#define SHRD_4(unit, src1, src2, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_SHRD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define SHRD_5(unit, src1, src2, dst, packet_continue)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_SHRD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define SHRD(...) _C7X_DISPATCH(SHRD, __VA_ARGS__)

/* Predicated SHRD — CCEXT0 pred */
#define SHRD_P_5(pred, unit, src1, src2, dst)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_SHRD_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define SHRD_P_6(pred, unit, src1, src2, dst, packet_continue)                                                         \
   (_SLOT_BEGIN(THAMES_INSN_SHRD_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(packet_continue))
#define SHRD_P(...) _C7X_DISPATCH(SHRD_P, __VA_ARGS__)

/* Immediate SHRD_I — shift right doubleword by immediate */
thames_encoded asm_SHRD_I(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue);

#define SHRD_I_4(unit, src, imm, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_SHRD_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define SHRD_I_5(unit, src, imm, dst, packet_continue)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_SHRD_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define SHRD_I(...) _C7X_DISPATCH(SHRD_I, __VA_ARGS__)
#endif
