/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VINTSP_H
#define C7X_VINTSP_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VINTSP(thames_reg src, thames_reg dst, uint32_t packet_continue);

/* VINTSP(unit, src, dst)
 * VINTSP(unit, src, dst, pc)
 * p[0:1]=src (VBL or SE0PP), p[2:3]=dst (VB/VBL/VBM) */
#define VINTSP_3(unit, src, dst)                                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VINTSP) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)             \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VINTSP_4(unit, src, dst, pc)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_VINTSP) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)             \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VINTSP(...) _C7X_DISPATCH(VINTSP, __VA_ARGS__)

#endif
