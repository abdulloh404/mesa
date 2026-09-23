/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSPTRUNC_H
#define C7X_VSPTRUNC_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VSPTRUNC(thames_reg src, thames_reg dst, uint32_t packet_continue);

/* VSPTRUNC(unit, src, dst)
 * VSPTRUNC(unit, src, dst, pc)
 * p[0:1]=src(VBL), p[2:3]=dst(VBL) */
#define VSPTRUNC_3(unit, src, dst)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VSPTRUNC) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)           \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VSPTRUNC_4(unit, src, dst, pc)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VSPTRUNC) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)           \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VSPTRUNC(...) _C7X_DISPATCH(VSPTRUNC, __VA_ARGS__)

#endif
