/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VMPYSP_H
#define C7X_VMPYSP_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VMPYSP(thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

/* VMPYSP(unit, src1, src2, dst)
 * VMPYSP(unit, src1, src2, dst, pc)
 * Register form or streaming (SE0PP/SE1PP) form.
 * p[0:1]=src1, p[2:3]=src2, p[4:5]=dst */
#define VMPYSP_4(unit, src1, src2, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VMPYSP) _SLOT_P(0, (THAMES_REG_##src1).bank) _SLOT_P(1, (THAMES_REG_##src1).num)           \
       _SLOT_P(2, (THAMES_REG_##src2).bank) _SLOT_P(3, (THAMES_REG_##src2).num) _SLOT_P(4, (THAMES_REG_##dst).bank)    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VMPYSP_5(unit, src1, src2, dst, pc)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_VMPYSP) _SLOT_P(0, (THAMES_REG_##src1).bank) _SLOT_P(1, (THAMES_REG_##src1).num)           \
       _SLOT_P(2, (THAMES_REG_##src2).bank) _SLOT_P(3, (THAMES_REG_##src2).num) _SLOT_P(4, (THAMES_REG_##dst).bank)    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VMPYSP(...) _C7X_DISPATCH(VMPYSP, __VA_ARGS__)

#endif
