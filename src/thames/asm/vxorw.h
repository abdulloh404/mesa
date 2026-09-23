/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VXORW_H
#define C7X_VXORW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VXORW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

#define VXORW_4(unit, src1, src2, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VXORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VXORW_5(unit, src1, src2, dst, pc)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VXORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VXORW(...) _C7X_DISPATCH(VXORW, __VA_ARGS__)

/* Predicated VXORW — CCEXT0 pred */
#define VXORW_P_5(pred, unit, src1, src2, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VXORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)               \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define VXORW_P_6(pred, unit, src1, src2, dst, pc)                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VXORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)               \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(pc))
#define VXORW_P(...) _C7X_DISPATCH(VXORW_P, __VA_ARGS__)
#endif
