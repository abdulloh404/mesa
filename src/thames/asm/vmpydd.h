/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VMPYDD_H
#define C7X_VMPYDD_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VMPYDD(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

/* VMPYDD(unit, src1, src2, dst)
 * VMPYDD(unit, src1, src2, dst, pc)
 * Unit .N2 only.  A source may be VB, VBM or SE0/SE1/SE0PP/SE1PP. */
#define VMPYDD_4(unit, src1, src2, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VMPYDD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VMPYDD_5(unit, src1, src2, dst, pc)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_VMPYDD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VMPYDD(...) _C7X_DISPATCH(VMPYDD, __VA_ARGS__)

#endif
