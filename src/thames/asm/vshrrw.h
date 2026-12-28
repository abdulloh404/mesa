/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSHRRW_H
#define C7X_VSHRRW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VSHRRW(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VSHRRW_I(thames_unit unit, thames_reg src, uint32_t imm, thames_reg dst, uint32_t packet_continue);

/* VSHRRW(unit, src, shift, dst)
 * VSHRRW(unit, src, shift, dst, pc)
 * Units .L2/.S2.  A source may be VB, VBL or SE0/SE1/SE0PP/SE1PP. */
#define VSHRRW_4(unit, src, shift, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VSHRRW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSHRRW_5(unit, src, shift, dst, pc)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_VSHRRW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSHRRW(...) _C7X_DISPATCH(VSHRRW, __VA_ARGS__)

/* VSHRRW_I(unit, src, imm, dst), with the count an immediate.  Unit .L2. */
#define VSHRRW_I_4(unit, src, imm, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VSHRRW_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)          \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(dst)).bank)              \
          _SLOT_P(5, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSHRRW_I_5(unit, src, imm, dst, pc)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_VSHRRW_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)          \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(dst)).bank)              \
          _SLOT_P(5, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSHRRW_I(...) _C7X_DISPATCH(VSHRRW_I, __VA_ARGS__)

#endif
