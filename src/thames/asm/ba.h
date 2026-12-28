/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_BA_H
#define C7X_BA_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_BA(thames_unit unit, thames_reg src, uint32_t packet_continue);

#define BA_2(unit, src)                                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_BA) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                     \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_PC(0))
#define BA_3(unit, src, pc)                                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_BA) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                     \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_PC(pc))
#define BA(...) _C7X_DISPATCH(BA, __VA_ARGS__)

#endif
