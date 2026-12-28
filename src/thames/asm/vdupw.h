/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VDUPW_H
#define C7X_VDUPW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VDUPW(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue);

/* VDUPW(unit, src, dst)  – pc defaults to 0 */
#define VDUPW_3(unit, src, dst)                                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_VDUPW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(         \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
/* VDUPW(unit, src, dst, pc) */
#define VDUPW_4(unit, src, dst, pc)                                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_VDUPW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(         \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VDUPW(...) _C7X_DISPATCH(VDUPW, __VA_ARGS__)
#endif
