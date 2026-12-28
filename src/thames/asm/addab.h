/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ADDAB_H
#define C7X_ADDAB_H

#include "asm_types.h"

thames_encoded asm_ADDAB(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r,
                         uint32_t packet_continue);

#define ADDAB_4(unit, src1, src2, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_ADDAB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define ADDAB_5(unit, src1, src2, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_ADDAB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(packet_continue))
#define ADDAB(...) _C7X_DISPATCH(ADDAB, __VA_ARGS__)
#define ADDAB_P_5(pred, unit, src1, src2, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_ADDAB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)               \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).num)                \
             _SLOT_P(8, (pred).neg) _SLOT_PC(0))
#define ADDAB_P_6(pred, unit, src1, src2, dst, packet_continue)                                                        \
   (_SLOT_BEGIN(THAMES_INSN_ADDAB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)               \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).num)                \
             _SLOT_P(8, (pred).neg) _SLOT_PC(packet_continue))
#define ADDAB_P(...) _C7X_DISPATCH(ADDAB_P, __VA_ARGS__)
#endif
