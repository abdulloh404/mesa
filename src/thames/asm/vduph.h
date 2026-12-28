/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VDUPH_H
#define C7X_VDUPH_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VDUPH(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue);

/* VDUPH(unit, src, dst)  – pc defaults to 0 */
#define VDUPH_3(unit, src, dst)                                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_VDUPH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(         \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
/* VDUPH(unit, src, dst, pc) */
#define VDUPH_4(unit, src, dst, pc)                                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_VDUPH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(         \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VDUPH(...) _C7X_DISPATCH(VDUPH, __VA_ARGS__)

#endif /* C7X_VDUPH_H */
