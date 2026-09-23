/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_NLCINITW_H
#define C7X_NLCINITW_H

#include "asm_types.h"

thames_encoded asm_NLCINITW(thames_unit unit, thames_reg src, uint32_t imm1, uint32_t imm2, uint32_t packet_continue);

/* NLCINITW(unit, src_reg, imm1, imm2) — nested loop controller init */
#define NLCINITW_4(unit, src, imm1, imm2)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_NLCINITW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)               \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_PC(0))
#define NLCINITW_5(unit, src, imm1, imm2, packet_continue)                                                             \
   (_SLOT_BEGIN(THAMES_INSN_NLCINITW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)               \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_PC(packet_continue))
#define NLCINITW(...) _C7X_DISPATCH(NLCINITW, __VA_ARGS__)
#endif
