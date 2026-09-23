/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VWUNPKD_H
#define C7X_VWUNPKD_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VWUNPKDL(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VWUNPKDH(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue);

/* VWUNPKDL(unit, src, dst) / VWUNPKDH(unit, src, dst), and the same with a
 * trailing packet-continue.  Unit .C2 only.  The source may be VB, VBM or
 * SE0/SE1/SE0PP/SE1PP. */
#define VWUNPKDL_3(unit, src, dst)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VWUNPKDL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)          \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VWUNPKDL_4(unit, src, dst, pc)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VWUNPKDL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)          \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VWUNPKDL(...) _C7X_DISPATCH(VWUNPKDL, __VA_ARGS__)

#define VWUNPKDH_3(unit, src, dst)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VWUNPKDH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)          \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VWUNPKDH_4(unit, src, dst, pc)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VWUNPKDH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)          \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VWUNPKDH(...) _C7X_DISPATCH(VWUNPKDH, __VA_ARGS__)

#endif
