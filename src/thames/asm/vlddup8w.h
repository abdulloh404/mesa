/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLDDUP8W_H
#define C7X_VLDDUP8W_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VLDDUP8W(uint32_t unit, thames_reg base, thames_reg dst, uint32_t packet_continue);

#define VLDDUP8W_3(unit, base, dst)                                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP8W) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank) _SLOT_P(     \
      2, (THAMES_REG_##base).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLDDUP8W_4(unit, base, dst, pc)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP8W) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank) _SLOT_P(     \
      2, (THAMES_REG_##base).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLDDUP8W(...) _C7X_DISPATCH(VLDDUP8W, __VA_ARGS__)

#endif
