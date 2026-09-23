/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_LDB_H
#define C7X_LDB_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_LDB(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated,
                       thames_pred pred, uint32_t packet_continue);

#define LDB_4(unit, base, offset, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_LDB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define LDB_5(unit, base, offset, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_LDB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDB(...) _C7X_DISPATCH(LDB, __VA_ARGS__)
#define LDB_P_5(pred, unit, base, offset, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_LDB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(0))
#define LDB_P_6(pred, unit, base, offset, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_LDB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                    \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define LDB_P(...) _C7X_DISPATCH(LDB_P, __VA_ARGS__)

thames_encoded asm_LDB_R(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t dreg_packed,
                         uint32_t predicated, thames_pred pred, uint32_t packet_continue);

/* LDB_R(unit, base, dreg, dst [, packet_continue])
 * dreg is a register used as index (A or D bank).
 * params[5] packs dreg_num (bits 3:0) | dreg_is_D (bit 4). */
#define LDB_R_4(unit, base, dreg, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_LDB_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 0)    \
             _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define LDB_R_5(unit, base, dreg, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_LDB_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 0)    \
             _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDB_R_P_5(pred, unit, base, dreg, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_LDB_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 1)    \
             _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define LDB_R_P_6(pred, unit, base, dreg, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_LDB_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##dreg).num) | (((THAMES_REG_##dreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 1)    \
             _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(packet_continue))
#define LDB_R(...)   _C7X_DISPATCH(LDB_R, __VA_ARGS__)
#define LDB_R_P(...) _C7X_DISPATCH(LDB_R_P, __VA_ARGS__)
#endif
