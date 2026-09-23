/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSPACKUHB_H
#define C7X_VSPACKUHB_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VSPACKUHB(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst,
                             uint32_t packet_continue);

/* VSPACKUHB(unit, src1, src2, dst)
 * VSPACKUHB(unit, src1, src2, dst, pc)
 * Unit .S2.  A source may be VB, VBL or SE0/SE1/SE0PP/SE1PP. */
#define VSPACKUHB_4(unit, src1, src2, dst)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VSPACKUHB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)        \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSPACKUHB_5(unit, src1, src2, dst, pc)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VSPACKUHB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)        \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSPACKUHB(...) _C7X_DISPATCH(VSPACKUHB, __VA_ARGS__)

#endif
