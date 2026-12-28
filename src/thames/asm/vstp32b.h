/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSTP32B_H
#define C7X_VSTP32B_H

#include "asm_types.h"

/* Predicate register tokens for the VSTP32B mask, P0-P7. */
#define PREG0 0u
#define PREG1 1u
#define PREG2 2u
#define PREG3 3u
#define PREG4 4u
#define PREG5 5u
#define PREG6 6u
#define PREG7 7u

thames_encoded asm_VSTP32B(thames_unit unit, uint32_t preg, thames_reg src, thames_reg base, uint32_t offset,
                           uint32_t packet_continue);

/* VSTP32B(unit, preg_num, VBx, Dn, offset) */
#define VSTP32B_5(unit, preg, src, base, offset)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VSTP32B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (preg))                                 \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).bank) _SLOT_P(3, (THAMES_REG_PASTE(src)).num) _SLOT_P(                       \
          4, (THAMES_REG_PASTE(base)).bank) _SLOT_P(5, (THAMES_REG_PASTE(base)).num) _SLOT_P(6, (offset)) _SLOT_PC(0))
#define VSTP32B_6(unit, preg, src, base, offset, packet_continue)                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VSTP32B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (preg))                                 \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).bank) _SLOT_P(3, (THAMES_REG_PASTE(src)).num)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(base)).bank) _SLOT_P(5, (THAMES_REG_PASTE(base)).num) _SLOT_P(6, (offset))      \
             _SLOT_PC(packet_continue))
#define VSTP32B(...) _C7X_DISPATCH(VSTP32B, __VA_ARGS__)

/* Predicated variant: VSTP32B_P(pred, unit, preg_num, VBx, Dn, offset) */
#define VSTP32B_P_6(pred, unit, preg, src, base, offset)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VSTP32B_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (preg))                               \
       _SLOT_P(2, (THAMES_REG_##src).bank) _SLOT_P(3, (THAMES_REG_##src).num) _SLOT_P(4, (THAMES_REG_##base).bank)     \
          _SLOT_P(5, (THAMES_REG_##base).num) _SLOT_P(6, (offset)) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num)      \
             _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define VSTP32B_P_7(pred, unit, preg, src, base, offset, packet_continue)                                              \
   (_SLOT_BEGIN(THAMES_INSN_VSTP32B_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (preg))                               \
       _SLOT_P(2, (THAMES_REG_##src).bank) _SLOT_P(3, (THAMES_REG_##src).num) _SLOT_P(4, (THAMES_REG_##base).bank)     \
          _SLOT_P(5, (THAMES_REG_##base).num) _SLOT_P(6, (offset)) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num)      \
             _SLOT_P(9, (pred).neg) _SLOT_PC(packet_continue))
#define VSTP32B_P(...) _C7X_DISPATCH(VSTP32B_P, __VA_ARGS__)
#endif
