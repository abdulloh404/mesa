/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWACLOSE_H
#define C7X_HWACLOSE_H

#include "asm_types.h"

thames_encoded asm_HWACLOSE(thames_unit unit, uint32_t packet_continue);

#define HWACLOSE_1(unit) (_SLOT_BEGIN(THAMES_INSN_HWACLOSE) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(0))
#define HWACLOSE_2(unit, packet_continue)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_HWACLOSE) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(packet_continue))
/* 3-arg form: HWACLOSE(S1, 0, pc) — the 0 operand is always zero (ISA-fixed) */
#define HWACLOSE_3(unit, _operand, packet_continue) HWACLOSE_2(unit, packet_continue)
#define HWACLOSE(...)                               _C7X_DISPATCH(HWACLOSE, __VA_ARGS__)
#endif
