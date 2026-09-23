/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSTP16B_H
#define C7X_VSTP16B_H

#include <stdint.h>
#include "asm_types.h"

/* VSTP16B — predicate-masked vector store 16 bytes.
 * Format: VSTP16B .D2 Pn,VBx,*base(offset) */
thames_encoded asm_VSTP16B(thames_unit unit, uint32_t preg, thames_reg src, thames_reg base, uint32_t offset,
                           uint32_t packet_continue);

/* VSTP16B(unit, preg_num, VBx, Dn, offset) */
#define VSTP16B_5(unit, preg, src, base, offset)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VSTP16B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (preg))                                 \
       _SLOT_P(2, (THAMES_REG_##src).bank) _SLOT_P(3, (THAMES_REG_##src).num) _SLOT_P(4, (THAMES_REG_##base).bank)     \
          _SLOT_P(5, (THAMES_REG_##base).num) _SLOT_P(6, (offset)) _SLOT_PC(0))
#define VSTP16B_6(unit, preg, src, base, offset, packet_continue)                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VSTP16B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (preg))                                 \
       _SLOT_P(2, (THAMES_REG_##src).bank) _SLOT_P(3, (THAMES_REG_##src).num) _SLOT_P(4, (THAMES_REG_##base).bank)     \
          _SLOT_P(5, (THAMES_REG_##base).num) _SLOT_P(6, (offset)) _SLOT_PC(packet_continue))
#define VSTP16B(...) _C7X_DISPATCH(VSTP16B, __VA_ARGS__)

#endif
