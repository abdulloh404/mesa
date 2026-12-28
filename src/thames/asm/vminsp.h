/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VMINSP_H
#define C7X_VMINSP_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VMINSP(thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

#define VMINSP_4(src1, src2, dst, pc)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_VMINSP) _SLOT_P(0, (THAMES_REG_##src1).bank) _SLOT_P(1, (THAMES_REG_##src1).num)           \
       _SLOT_P(2, (THAMES_REG_##src2).bank) _SLOT_P(3, (THAMES_REG_##src2).num) _SLOT_P(4, (THAMES_REG_##dst).bank)    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_P(8, 0) _SLOT_P(9, 0) _SLOT_PC(pc))
#define VMINSP_3(src1, src2, dst) VMINSP_4(src1, src2, dst, 0)
#define VMINSP(...)               _C7X_DISPATCH(VMINSP, __VA_ARGS__)

#endif
