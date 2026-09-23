/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VGETUH_H
#define C7X_VGETUH_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VGETUH(uint32_t cucr_index, uint32_t imm, thames_reg dst, uint32_t packet_continue);

#define VGETUH_4(unit, cucr, imm, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VGETUH) _SLOT_P(0, (THAMES_REG_##cucr).num) _SLOT_P(1, (imm))                              \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VGETUH_5(unit, cucr, imm, dst, pc)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VGETUH) _SLOT_P(0, (THAMES_REG_##cucr).num) _SLOT_P(1, (imm))                              \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VGETUH(...) _C7X_DISPATCH(VGETUH, __VA_ARGS__)
#endif
