/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_NOP_H
#define C7X_NOP_H

#include "asm_types.h"

thames_encoded asm_NOP(uint32_t count, int packet_continue);

#define NOP_1(count)                  (_SLOT_BEGIN(THAMES_INSN_NOP) _SLOT_P(0, (count)) _SLOT_PC(0))
#define NOP_2(count, packet_continue) (_SLOT_BEGIN(THAMES_INSN_NOP) _SLOT_P(0, (count)) _SLOT_PC(packet_continue))
#define NOP(...)                      _C7X_DISPATCH(NOP, __VA_ARGS__)
#endif
