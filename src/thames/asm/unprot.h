/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_UNPROT_H
#define C7X_UNPROT_H

#include "asm_types.h"

thames_encoded asm_UNPROT(uint32_t imm, uint32_t packet_continue);

#define UNPROT_1(imm)     (_SLOT_BEGIN(THAMES_INSN_UNPROT) _SLOT_P(0, (imm)) _SLOT_PC(0))
#define UNPROT_2(imm, pc) (_SLOT_BEGIN(THAMES_INSN_UNPROT) _SLOT_P(0, (imm)) _SLOT_PC(pc))
#define UNPROT(...)       _C7X_DISPATCH(UNPROT, __VA_ARGS__)
#endif
