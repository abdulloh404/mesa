/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_LDUW_H
#define C7X_LDUW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_LDUW(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated,
                        thames_pred pred, uint32_t packet_continue);

#define LDUW_4(unit, base, offset, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_LDUW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(dst)).bank)              \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).num) _SLOT_P(3, (THAMES_REG_PASTE(base)).bank)                               \
          _SLOT_P(4, (THAMES_REG_PASTE(base)).num) _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0)      \
             _SLOT_P(9, 0) _SLOT_PC(0))
#define LDUW_5(unit, base, offset, dst, packet_continue)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_LDUW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(dst)).bank)              \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).num) _SLOT_P(3, (THAMES_REG_PASTE(base)).bank)                               \
          _SLOT_P(4, (THAMES_REG_PASTE(base)).num) _SLOT_P(5, (offset)) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0)      \
             _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDUW(...) _C7X_DISPATCH(LDUW, __VA_ARGS__)
#define LDUW_P_5(pred, unit, base, offset, dst)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_LDUW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                   \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(0))
#define LDUW_P_6(pred, unit, base, offset, dst, packet_continue)                                                       \
   (_SLOT_BEGIN(THAMES_INSN_LDUW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                   \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define LDUW_P(...) _C7X_DISPATCH(LDUW_P, __VA_ARGS__)

/* LDUW_R – register-indexed load unsigned word */
thames_encoded asm_LDUW_R(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t dreg_packed,
                          uint32_t predicated, thames_pred pred, uint32_t packet_continue);

#define LDUW_R_4(unit, base, offreg, dst)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_LDUW_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                 \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##offreg).num) | (((THAMES_REG_##offreg).bank == BANK_D) ? 0x10u : 0u))              \
             _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define LDUW_R_5(unit, base, offreg, dst, packet_continue)                                                             \
   (_SLOT_BEGIN(THAMES_INSN_LDUW_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                 \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##offreg).num) | (((THAMES_REG_##offreg).bank == BANK_D) ? 0x10u : 0u))              \
             _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDUW_R(...) _C7X_DISPATCH(LDUW_R, __VA_ARGS__)
#define LDUW_R_P_5(pred, unit, base, offreg, dst)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_LDUW_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                 \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, ((THAMES_REG_##offreg).num) | (((THAMES_REG_##offreg).bank == BANK_D) ? 0x10u : 0u))              \
             _SLOT_P(6, 1) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define LDUW_R_P_6(pred, unit, base, offreg, dst, packet_continue)                                                     \
   (_SLOT_BEGIN(THAMES_INSN_LDUW_R) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank) _SLOT_P(        \
      2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)              \
       _SLOT_P(5, ((THAMES_REG_##offreg).num) | (((THAMES_REG_##offreg).bank == BANK_D) ? 0x10u : 0u)) _SLOT_P(6, 1)   \
          _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(packet_continue))
#define LDUW_R_P(...) _C7X_DISPATCH(LDUW_R_P, __VA_ARGS__)

/* LDUW_SA1 – streaming-address load: LDUW .D1 *base(SA1++),BLn */
thames_encoded asm_LDUW_SA1(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t packet_continue);

#define LDUW_SA1_4(unit, base, sa1_tok, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_LDUW_SA1) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)               \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, 0) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(0))
#define LDUW_SA1_5(unit, base, sa1_tok, dst, packet_continue)                                                          \
   (_SLOT_BEGIN(THAMES_INSN_LDUW_SA1) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)               \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, 0) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(packet_continue))
#define LDUW_SA1(...) _C7X_DISPATCH(LDUW_SA1, __VA_ARGS__)
#endif
