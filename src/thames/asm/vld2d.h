/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLD2D_H
#define C7X_VLD2D_H

#include <stdint.h>
#include "asm_types.h"

/* VLD2D — loads 2 doublewords from memory.  Base register may be A0-A13,
 * D0-D15 or PC; the destination may be VB0-VB15, VBL0-VBL3 or VBM0-VBM3. */
thames_encoded asm_VLD2D(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);

/* p[0:1]=base, p[2]=offset, p[3:4]=dst */
#define VLD2D_4(unit, base, offset, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VLD2D) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)            \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD2D_5(unit, base, offset, dst, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VLD2D) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num) _SLOT_P(   \
      2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define VLD2D(...) _C7X_DISPATCH(VLD2D, __VA_ARGS__)

#endif
