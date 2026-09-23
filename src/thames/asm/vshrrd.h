/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSHRRD_H
#define C7X_VSHRRD_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VSHRRD(thames_unit unit, thames_reg src, uint32_t imm, thames_reg dst, uint32_t packet_continue);

/* VSHRRD(unit, src, imm, dst)
 * VSHRRD(unit, src, imm, dst, pc)
 * Units .L2/.S2.  The source may be VB, VBL or SE0/SE1/SE0PP/SE1PP. */
#define VSHRRD_4(unit, src, imm, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_VSHRRD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(dst)).bank)              \
          _SLOT_P(5, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSHRRD_5(unit, src, imm, dst, pc)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VSHRRD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(dst)).bank)              \
          _SLOT_P(5, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSHRRD(...) _C7X_DISPATCH(VSHRRD, __VA_ARGS__)

#endif
