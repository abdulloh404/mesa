/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_STKD_H
#define C7X_STKD_H

#include <stdint.h>
#include "asm_types.h"

/* STKD — Store K doubleword: STKD .D1 imm,*base(offset)
 * Same field layout as STKW but operand_low6 = 0x37 (unpredicated, D1).
 * Only the .D1 form is encoded. */
thames_encoded asm_STKD(thames_unit unit, uint32_t imm, thames_reg base_r, uint32_t offset, uint32_t predicated,
                        uint32_t pred_reg, uint32_t pred_neg, uint32_t packet_continue);

#define STKD_4(unit, imm, base, offset)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_STKD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                     \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_P(5, 0)     \
          _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_PC(0))
#define STKD_5(unit, imm, base, offset, packet_continue)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_STKD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                     \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_P(5, 0)     \
          _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_PC(packet_continue))
#define STKD(...) _C7X_DISPATCH(STKD, __VA_ARGS__)

#endif
