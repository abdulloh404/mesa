/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLDDUP16H_H
#define C7X_VLDDUP16H_H

#include <stdint.h>
#include "asm_types.h"

/* VLDDUP16H .D1 *base(offset),VBLx  — duplicate-load 16 halfwords */
thames_encoded asm_VLDDUP16H(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);

#define VLDDUP16H_4(unit, base, offset, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP16H) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLDDUP16H_5(unit, base, offset, dst, pc)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP16H) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLDDUP16H(...) _C7X_DISPATCH(VLDDUP16H, __VA_ARGS__)

#endif
