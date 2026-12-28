/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_CALLA_H
#define C7X_CALLA_H

#include "asm_types.h"

thames_encoded asm_CALLA(thames_unit unit, thames_reg src, uint32_t packet_continue);

#define CALLA_3(unit, src, packet_continue)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_CALLA) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_PC(packet_continue))
#define CALLA_2(unit, src)                                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_CALLA) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_PC(0))
#define CALLA(...) _C7X_DISPATCH(CALLA, __VA_ARGS__)
#endif
