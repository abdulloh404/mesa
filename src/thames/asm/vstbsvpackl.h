/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSTBSVPACKL_H
#define C7X_VSTBSVPACKL_H

#include <stdint.h>
#include "asm_types.h"

/* VSTBSVPACKL — Vector Store Byte Saturating Pack Low (SA0++ form)
 * Format: VSTBSVPACKL .D2 VBx,*base(SA0++) */
thames_encoded asm_VSTBSVPACKL(thames_unit unit, thames_reg src, thames_reg base, uint32_t packet_continue);

#define VSTBSVPACKL_3(unit, src, base)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VSTBSVPACKL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(   \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num) _SLOT_PC(0))
#define VSTBSVPACKL_4(unit, src, base, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VSTBSVPACKL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)            \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_PC(packet_continue))
#define VSTBSVPACKL(...) _C7X_DISPATCH(VSTBSVPACKL, __VA_ARGS__)

#endif
