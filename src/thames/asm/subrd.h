/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SUBRD_H
#define C7X_SUBRD_H

#include "asm_types.h"

thames_encoded asm_SUBRD(thames_unit unit, thames_reg src_r, int32_t imm, thames_reg dst_r, uint32_t packet_continue);

/* SUBRD(unit, src_reg, imm, dst_reg) — assembly operand order */
#define SUBRD_4(unit, src, imm, dst)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_SUBRD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define SUBRD_5(unit, src, imm, dst, packet_continue)                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_SUBRD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define SUBRD(...) _C7X_DISPATCH(SUBRD, __VA_ARGS__)

/* Predicated SUBRD — CCEXT0 pred */
#define SUBRD_P_5(pred, unit, src, imm, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_SUBRD_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(0))
#define SUBRD_P_6(pred, unit, src, imm, dst, packet_continue)                                                          \
   (_SLOT_BEGIN(THAMES_INSN_SUBRD_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define SUBRD_P(...) _C7X_DISPATCH(SUBRD_P, __VA_ARGS__)
#endif
