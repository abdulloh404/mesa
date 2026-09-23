/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VMAXSP_H
#define C7X_VMAXSP_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VMAXSP(thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

#define VMAXSP_4(src1, src2, dst, pc)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_VMAXSP) _SLOT_P(0, (THAMES_REG_##src1).bank) _SLOT_P(1, (THAMES_REG_##src1).num)           \
       _SLOT_P(2, (THAMES_REG_##src2).bank) _SLOT_P(3, (THAMES_REG_##src2).num) _SLOT_P(4, (THAMES_REG_##dst).bank)    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(pc))
#define VMAXSP_3(src1, src2, dst) VMAXSP_4(src1, src2, dst, 0)
#define VMAXSP(...)               _C7X_DISPATCH(VMAXSP, __VA_ARGS__)

#endif
