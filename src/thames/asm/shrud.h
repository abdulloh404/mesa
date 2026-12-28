/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SHRUD_H
#define C7X_SHRUD_H

#include "asm_types.h"

/* Immediate form: SHRUD_I(unit, src, imm, dst) */
thames_encoded asm_SHRUD_I(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r,
                           uint32_t packet_continue);

/* Register form: SHRUD(unit, src, shift_reg, dst) */
thames_encoded asm_SHRUD(thames_unit unit, thames_reg src_r, thames_reg shift_r, thames_reg dst_r,
                         uint32_t packet_continue);

#define SHRUD_4(unit, src, shift, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_SHRUD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define SHRUD_5(unit, src, shift, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_SHRUD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define SHRUD(...) _C7X_DISPATCH(SHRUD, __VA_ARGS__)

/* Predicated SHRUD — always CCEXT0 */
#define SHRUD_P_5(pred, unit, src, shift, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_SHRUD_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define SHRUD_P_6(pred, unit, src, shift, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_SHRUD_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(packet_continue))
#define SHRUD_P(...) _C7X_DISPATCH(SHRUD_P, __VA_ARGS__)

#define SHRUD_I_4(unit, src, imm, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_SHRUD_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define SHRUD_I_5(unit, src, imm, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_SHRUD_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define SHRUD_I(...) _C7X_DISPATCH(SHRUD_I, __VA_ARGS__)

/* Predicated SHRUD_I — always CCEXT0 */
#define SHRUD_I_P_5(pred, unit, src, imm, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_SHRUD_I_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)              \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(0))
#define SHRUD_I_P_6(pred, unit, src, imm, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_SHRUD_I_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)              \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define SHRUD_I_P(...) _C7X_DISPATCH(SHRUD_I_P, __VA_ARGS__)
#endif
