/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VADDW_H
#define C7X_VADDW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VADDW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

/* VADDW(unit, src1, src2, dst)
 * VADDW(unit, src1, src2, dst, pc)
 * Units .L2/.S2/.M2/.C2.  A source may be VB, the unit's second vector file
 * (VBL on .L2/.S2, VBM on .M2/.C2) or SE0/SE1/SE0PP/SE1PP. */
#define VADDW_4(unit, src1, src2, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VADDW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VADDW_5(unit, src1, src2, dst, pc)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VADDW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VADDW(...) _C7X_DISPATCH(VADDW, __VA_ARGS__)

#endif
