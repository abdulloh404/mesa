/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_VST16H_H
#define THAMES_VST16H_H

#include <stdint.h>
#include "asm_types.h"

/* VST16H source is always VB0, iterator is always SA0++ (implicit in ISA encoding) */

thames_encoded asm_VST16H(thames_reg base_r, uint32_t packet_continue);

#define VST16H_2(unit, base)                                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VST16H) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)           \
       _SLOT_PC(0))
#define VST16H_3(unit, base, pc)                                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VST16H) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)           \
       _SLOT_PC(pc))
#define VST16H(...) _C7X_DISPATCH(VST16H, __VA_ARGS__)

/* Immediate offset form: VST16H .D2 VBx,*Dn(offset) */
thames_encoded asm_VST16H_OFF(thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue);

#define VST16H_OFF_4(unit, src, base, offset)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VST16H_OFF) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)         \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(0))
#define VST16H_OFF_5(unit, src, base, offset, pc)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VST16H_OFF) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)         \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(pc))
#define VST16H_OFF(...) _C7X_DISPATCH(VST16H_OFF, __VA_ARGS__)
#endif
