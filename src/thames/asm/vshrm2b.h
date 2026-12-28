/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSHRM2B_H
#define C7X_VSHRM2B_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VSHRM2B(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst,
                           uint32_t packet_continue);

#define VSHRM2B_4(unit, src, shift, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VSHRM2B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))

#define VSHRM2B_5(unit, src, shift, dst, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VSHRM2B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(pc))

#define VSHRM2B(...) _C7X_DISPATCH(VSHRM2B, __VA_ARGS__)

#endif
