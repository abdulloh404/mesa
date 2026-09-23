/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_LDH_H
#define C7X_LDH_H

#include "asm_types.h"

/* LDH – load halfword (signed) */
thames_encoded asm_LDH(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated,
                       thames_pred pred, uint32_t packet_continue);

/* LDUH – load halfword (unsigned) */
thames_encoded asm_LDUH(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated,
                        thames_pred pred, uint32_t packet_continue);

#define LDH_4(unit, base, offset, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_LDH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define LDH_5(unit, base, offset, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_LDH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDH(...) _C7X_DISPATCH(LDH, __VA_ARGS__)
#define LDH_P_5(pred, unit, base, offset, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_LDH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(0))
#define LDH_P_6(pred, unit, base, offset, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_LDH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define LDH_P(...) _C7X_DISPATCH(LDH_P, __VA_ARGS__)

#define LDUH_4(unit, base, offset, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_LDUH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                   \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define LDUH_5(unit, base, offset, dst, packet_continue)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_LDUH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                   \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDUH(...) _C7X_DISPATCH(LDUH, __VA_ARGS__)
#define LDUH_P_5(pred, unit, base, offset, dst)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_LDUH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                   \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(0))
#define LDUH_P_6(pred, unit, base, offset, dst, packet_continue)                                                       \
   (_SLOT_BEGIN(THAMES_INSN_LDUH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                   \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define LDUH_P(...) _C7X_DISPATCH(LDUH_P, __VA_ARGS__)

/* LDH_R – register-indexed load halfword */
thames_encoded asm_LDH_R(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t dreg_packed,
                         uint32_t predicated, thames_pred pred, uint32_t packet_continue);

#define LDH_R_4(unit, base, dreg, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_LDH_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 0)    \
             _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define LDH_R_5(unit, base, dreg, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_LDH_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 0)    \
             _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDH_R_P_5(pred, unit, base, dreg, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_LDH_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 1)    \
             _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define LDH_R_P_6(pred, unit, base, dreg, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_LDH_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 1)    \
             _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(packet_continue))
#define LDH_R(...)   _C7X_DISPATCH(LDH_R, __VA_ARGS__)
#define LDH_R_P(...) _C7X_DISPATCH(LDH_R_P, __VA_ARGS__)

#endif
