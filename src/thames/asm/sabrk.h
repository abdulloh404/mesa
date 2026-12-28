/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SABRK_H
#define C7X_SABRK_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_SABRK(uint32_t level, uint32_t sa_index, uint32_t packet_continue);

#define SABRK_3(unit, level, sa)     (_SLOT_BEGIN(THAMES_INSN_SABRK) _SLOT_P(0, (level)) _SLOT_P(1, (sa)) _SLOT_PC(0))
#define SABRK_4(unit, level, sa, pc) (_SLOT_BEGIN(THAMES_INSN_SABRK) _SLOT_P(0, (level)) _SLOT_P(1, (sa)) _SLOT_PC(pc))
#define SABRK(...)                   _C7X_DISPATCH(SABRK, __VA_ARGS__)

thames_encoded asm_SABRK_M2(uint32_t level, uint32_t sa_index, uint32_t packet_continue);

#define SABRK_M2_3(unit, level, sa) (_SLOT_BEGIN(THAMES_INSN_SABRK_M2) _SLOT_P(0, (level)) _SLOT_P(1, (sa)) _SLOT_PC(0))
#define SABRK_M2_4(unit, level, sa, pc)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_SABRK_M2) _SLOT_P(0, (level)) _SLOT_P(1, (sa)) _SLOT_PC(pc))
#define SABRK_M2(...) _C7X_DISPATCH(SABRK_M2, __VA_ARGS__)
#endif
