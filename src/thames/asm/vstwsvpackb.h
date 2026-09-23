/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSTWSVPACKB_H
#define C7X_VSTWSVPACKB_H

#include <stdint.h>
#include "asm_types.h"

/* VSTWSVPACKB — Vector Store Word Saturating Pack Byte (SA0++ form)
 * Format: VSTWSVPACKB .D2 VBx,*base(SA0++) */
thames_encoded asm_VSTWSVPACKB(thames_unit unit, thames_reg src, thames_reg base, uint32_t packet_continue);

#define VSTWSVPACKB_3(unit, src, base)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VSTWSVPACKB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)       \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(base)).bank)                               \
          _SLOT_P(4, (THAMES_REG_PASTE(base)).num) _SLOT_PC(0))
#define VSTWSVPACKB_4(unit, src, base, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VSTWSVPACKB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)       \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(base)).bank)                               \
          _SLOT_P(4, (THAMES_REG_PASTE(base)).num) _SLOT_PC(packet_continue))
#define VSTWSVPACKB(...) _C7X_DISPATCH(VSTWSVPACKB, __VA_ARGS__)

#endif
