/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VDUPB_H
#define C7X_VDUPB_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VDUPB(thames_unit unit, thames_reg src, uint32_t vb_num, uint32_t packet_continue);

#define VDUPB_3(unit, src, vb)                                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VDUPB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(         \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##vb).bank) _SLOT_P(4, (THAMES_REG_##vb).num) _SLOT_PC(0))
#define VDUPB_4(unit, src, vb, pc)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VDUPB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(         \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##vb).bank) _SLOT_P(4, (THAMES_REG_##vb).num) _SLOT_PC(pc))
#define VDUPB(...) _C7X_DISPATCH(VDUPB, __VA_ARGS__)
#endif
