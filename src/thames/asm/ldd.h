/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_LDD_H
#define C7X_LDD_H

#include "asm_types.h"

thames_encoded asm_LDD(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated,
                       thames_pred pred, uint32_t packet_continue);

#define LDD_4(unit, base, offset, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_LDD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(dst)).bank)               \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).num) _SLOT_P(3, (THAMES_REG_PASTE(base)).bank)                               \
          _SLOT_P(4, (THAMES_REG_PASTE(base)).num) _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0)      \
             _SLOT_P(9, 0) _SLOT_PC(0))
#define LDD_5(unit, base, offset, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_LDD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(dst)).bank)               \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).num) _SLOT_P(3, (THAMES_REG_PASTE(base)).bank)                               \
          _SLOT_P(4, (THAMES_REG_PASTE(base)).num) _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0)      \
             _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDD(...) _C7X_DISPATCH(LDD, __VA_ARGS__)
#define LDD_P_5(pred, unit, base, offset, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_LDD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(0))
#define LDD_P_6(pred, unit, base, offset, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_LDD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define LDD_P(...) _C7X_DISPATCH(LDD_P, __VA_ARGS__)

/* LDD_R – register-indexed load doubleword */
thames_encoded asm_LDD_R(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t dreg_packed,
                         uint32_t predicated, thames_pred pred, uint32_t packet_continue);

#define LDD_R_4(unit, base, dreg, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_LDD_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 0)    \
             _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define LDD_R_5(unit, base, dreg, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_LDD_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 0)    \
             _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDD_R_P_5(pred, unit, base, dreg, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_LDD_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 1)    \
             _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define LDD_R_P_6(pred, unit, base, dreg, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_LDD_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 1)    \
             _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(packet_continue))
#define LDD_R(...)   _C7X_DISPATCH(LDD_R, __VA_ARGS__)
#define LDD_R_P(...) _C7X_DISPATCH(LDD_R_P, __VA_ARGS__)
#endif
