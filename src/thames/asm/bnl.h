/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_BNL_H
#define C7X_BNL_H
#include "asm_types.h"
thames_encoded asm_BNL(uint32_t target_word_index, uint32_t packet_continue);
#define BNL_2(unit, twi)     (_SLOT_BEGIN(THAMES_INSN_BNL) _SLOT_P(0, (twi)) _SLOT_PC(0))
#define BNL_3(unit, twi, pc) (_SLOT_BEGIN(THAMES_INSN_BNL) _SLOT_P(0, (twi)) _SLOT_PC(pc))
#define BNL(...)             _C7X_DISPATCH(BNL, __VA_ARGS__)
#endif
