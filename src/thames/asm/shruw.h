/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SHRUW_H
#define C7X_SHRUW_H

#include "asm_types.h"

thames_encoded asm_SHRUW(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue);

#define SHRUW_4(unit, src, imm, dst)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_SHRUW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define SHRUW_5(unit, src, imm, dst, packet_continue)                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_SHRUW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define SHRUW(...) _C7X_DISPATCH(SHRUW, __VA_ARGS__)

/* Predicated SHRUW — CCEXT0 pred */
#define SHRUW_P_5(pred, unit, src, imm, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_SHRUW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(0))
#define SHRUW_P_6(pred, unit, src, imm, dst, packet_continue)                                                          \
   (_SLOT_BEGIN(THAMES_INSN_SHRUW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define SHRUW_P(...) _C7X_DISPATCH(SHRUW_P, __VA_ARGS__)

/* Register-register SHRUW: SHRUW_R(unit, src, shift, dst) */
thames_encoded asm_SHRUW_R(thames_unit unit, thames_reg src_r, thames_reg shift_r, thames_reg dst_r,
                           uint32_t packet_continue);

#define SHRUW_R_4(unit, src, shift, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_SHRUW_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define SHRUW_R_5(unit, src, shift, dst, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_SHRUW_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define SHRUW_R(...) _C7X_DISPATCH(SHRUW_R, __VA_ARGS__)
#endif
