/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SHLD_H
#define C7X_SHLD_H

#include "asm_types.h"

/* Immediate form: SHLD(unit, src, imm, dst) */
thames_encoded asm_SHLD_I(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue);

/* Register form: SHLD(unit, src, shift_reg, dst) */
thames_encoded asm_SHLD(thames_unit unit, thames_reg src_r, thames_reg shift_r, thames_reg dst_r,
                        uint32_t packet_continue);

#define SHLD_4(unit, src, shift, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_SHLD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##shift).bank)            \
          _SLOT_P(6, (THAMES_REG_##shift).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)  \
             _SLOT_PC(0))
#define SHLD_5(unit, src, shift, dst, packet_continue)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_SHLD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, 0) _SLOT_P(4, 0) _SLOT_P(5, (THAMES_REG_##shift).bank)            \
          _SLOT_P(6, (THAMES_REG_##shift).num) _SLOT_P(7, (THAMES_REG_##dst).bank) _SLOT_P(8, (THAMES_REG_##dst).num)  \
             _SLOT_PC(packet_continue))
#define SHLD(...) _C7X_DISPATCH(SHLD, __VA_ARGS__)
#define SHLD_I_4(unit, src, imm, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_SHLD_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define SHLD_I_5(unit, src, imm, dst, packet_continue)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_SHLD_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define SHLD_I(...) _C7X_DISPATCH(SHLD_I, __VA_ARGS__)

/* Predicated SHLD_I — CCEXT0 pred */
#define SHLD_I_P_5(pred, unit, src, imm, dst)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_SHLD_I_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)               \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(0))
#define SHLD_I_P_6(pred, unit, src, imm, dst, packet_continue)                                                         \
   (_SLOT_BEGIN(THAMES_INSN_SHLD_I_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)               \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define SHLD_I_P(...) _C7X_DISPATCH(SHLD_I_P, __VA_ARGS__)
#endif
