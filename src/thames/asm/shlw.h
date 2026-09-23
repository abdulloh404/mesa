/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SHLW_H
#define C7X_SHLW_H

#include "asm_types.h"

thames_encoded asm_SHLW(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue);

#define SHLW_4(unit, src, imm, dst)                                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_SHLW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define SHLW_5(unit, src, imm, dst, packet_continue)                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_SHLW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define SHLW(...) _C7X_DISPATCH(SHLW, __VA_ARGS__)

/* SHLW_P(pred, unit, src, imm, dst[, pc]) -- predicate rides the CCEXT word.
 * p[0]=unit, p[1:2]=src, p[3]=imm, p[4:5]=dst, p[6:8]=pred */
#define SHLW_P_5(pred, unit, src, imm, dst)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_SHLW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(0))
#define SHLW_P_6(pred, unit, src, imm, dst, pc)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_SHLW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(pc))
#define SHLW_P(...) _C7X_DISPATCH(SHLW_P, __VA_ARGS__)
#endif
