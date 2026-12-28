/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SACLOSE_H
#define C7X_SACLOSE_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_SACLOSE(uint32_t sa_index, uint32_t packet_continue);

#define SACLOSE_2(unit, sa)     (_SLOT_BEGIN(THAMES_INSN_SACLOSE) _SLOT_P(0, (sa)) _SLOT_PC(0))
#define SACLOSE_3(unit, sa, pc) (_SLOT_BEGIN(THAMES_INSN_SACLOSE) _SLOT_P(0, (sa)) _SLOT_PC(pc))
#define SACLOSE(...)            _C7X_DISPATCH(SACLOSE, __VA_ARGS__)
#endif
