/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_TICK_H
#define C7X_TICK_H
#include "asm_types.h"
thames_encoded asm_TICK(uint32_t packet_continue);
#define TICK_0()   (_SLOT_BEGIN(THAMES_INSN_TICK) _SLOT_PC(0))
#define TICK_1(pc) (_SLOT_BEGIN(THAMES_INSN_TICK) _SLOT_PC(pc))
#define TICK(...)  _C7X_DISPATCH(TICK, __VA_ARGS__)
#endif
