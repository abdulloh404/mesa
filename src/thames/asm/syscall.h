/*
 * Copyright (c) 2026 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SYSCALL_H
#define C7X_SYSCALL_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_SYSCALL(thames_unit unit, uint32_t number, uint32_t packet_continue);

#define SYSCALL_2(unit, number) \
   (_SLOT_BEGIN(THAMES_INSN_SYSCALL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (number)) _SLOT_PC(0))
#define SYSCALL_3(unit, number, pc) \
   (_SLOT_BEGIN(THAMES_INSN_SYSCALL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (number)) _SLOT_PC(pc))
#define SYSCALL(...) _C7X_DISPATCH(SYSCALL, __VA_ARGS__)
#endif
