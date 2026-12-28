/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VBUNPKWU_H
#define C7X_VBUNPKWU_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VBUNPKWU(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue);

/* VBUNPKWU(unit, src, dst)
 * VBUNPKWU(unit, src, dst, pc)
 * Unit .C2 only.  The source may be VB, VBM or SE0/SE1/SE0PP/SE1PP. */
#define VBUNPKWU_3(unit, src, dst)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VBUNPKWU) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)          \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VBUNPKWU_4(unit, src, dst, pc)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VBUNPKWU) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)          \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VBUNPKWU(...) _C7X_DISPATCH(VBUNPKWU, __VA_ARGS__)

#endif
