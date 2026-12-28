/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VPACKL4_H
#define C7X_VPACKL4_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VPACKL4(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst,
                           uint32_t packet_continue);

/* VPACKL4(unit, src1, src2, dst)  – pc defaults to 0 */
#define VPACKL4_4(unit, src1, src2, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VPACKL4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)               \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
/* VPACKL4(unit, src1, src2, dst, pc) */
#define VPACKL4_5(unit, src1, src2, dst, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VPACKL4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)               \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VPACKL4(...) _C7X_DISPATCH(VPACKL4, __VA_ARGS__)
#endif
