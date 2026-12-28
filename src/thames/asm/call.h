/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_CALL_H
#define C7X_CALL_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_CALL(int32_t offset, uint32_t packet_continue);

#define CALL_2(unit, offset) (_SLOT_BEGIN(THAMES_INSN_CALL) _SLOT_P(0, (offset)) _SLOT_PC(0))
#define CALL_3(unit, offset, packet_continue)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_CALL) _SLOT_P(0, (offset)) _SLOT_PC(packet_continue))
#define CALL(...) _C7X_DISPATCH(CALL, __VA_ARGS__)
#endif
