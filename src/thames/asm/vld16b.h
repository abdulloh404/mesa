/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLD16B_H
#define C7X_VLD16B_H

#include <stdint.h>
#include "asm_types.h"

/* VLD16B post-increment — load 16 bytes with post-increment.  Base register
 * may be A0-A13 or D0-D15; the destination may be VB0-VB15, VBL0-VBL3 or
 * VBM0-VBM3. */
thames_encoded asm_VLD16B_PI(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);

/* p[0:1]=base, p[2]=offset, p[3:4]=dst */
#define VLD16B_PI_4(unit, base, offset, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VLD16B_PI) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD16B_PI_5(unit, base, offset, dst, packet_continue)                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VLD16B_PI) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)                     \
          _SLOT_PC(packet_continue))
#define VLD16B_PI(...) _C7X_DISPATCH(VLD16B_PI, __VA_ARGS__)

#endif
