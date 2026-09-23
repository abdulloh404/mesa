/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VST8W_H
#define C7X_VST8W_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VST8W(thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue);

#define VST8W_4(unit, src, base, offset)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VST8W) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)              \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(0))
#define VST8W_5(unit, src, base, offset, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VST8W) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)              \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(pc))
#define VST8W(...) _C7X_DISPATCH(VST8W, __VA_ARGS__)

/* SA0++ streaming offset form */
thames_encoded asm_VST8W_SA0PP(thames_reg src, thames_reg base, uint32_t packet_continue);
#define VST8W_SA0PP_3(unit, src, base)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VST8W_SA0PP) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)        \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_PC(0))
#define VST8W_SA0PP_4(unit, src, base, pc)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VST8W_SA0PP) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)        \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_PC(pc))
#define VST8W_SA0PP(...) _C7X_DISPATCH(VST8W_SA0PP, __VA_ARGS__)
#endif
