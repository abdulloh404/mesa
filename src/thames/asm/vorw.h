/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VORW_H
#define C7X_VORW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VORW(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

#define VORW_3(unit, src1, src2, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_VORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VORW_4(unit, src1, src2, dst) VORW_3(unit, src1, src2, dst)
#define VORW_5(unit, src1, src2, dst, pc)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VORW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VORW(...) _C7X_DISPATCH(VORW, __VA_ARGS__)

#define VORW_P_5(pred, unit, src1, src2, dst)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).num)                \
             _SLOT_P(8, (pred).neg) _SLOT_PC(0))
#define VORW_P_6(pred, unit, src1, src2, dst, packet_continue)                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VORW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).num)                \
             _SLOT_P(8, (pred).neg) _SLOT_PC(packet_continue))
#define VORW_P(...) _C7X_DISPATCH(VORW_P, __VA_ARGS__)
#endif
