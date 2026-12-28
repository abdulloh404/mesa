/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_CMPGTD_H
#define C7X_CMPGTD_H

#include "asm_types.h"

thames_encoded asm_CMPGTD(thames_unit unit, thames_reg src1_r, thames_reg src2_r, thames_reg dst_r,
                          uint32_t packet_continue);

#define CMPGTD_4(unit, src1, src2, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_CMPGTD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define CMPGTD_5(unit, src1, src2, dst, packet_continue)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_CMPGTD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)                \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define CMPGTD(...) _C7X_DISPATCH(CMPGTD, __VA_ARGS__)

/* Predicated CMPGTD — CCEXT0 pred */
#define CMPGTD_P_5(pred, unit, src1, src2, dst)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_CMPGTD_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)              \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define CMPGTD_P_6(pred, unit, src1, src2, dst, packet_continue)                                                       \
   (_SLOT_BEGIN(THAMES_INSN_CMPGTD_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)              \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(packet_continue))
#define CMPGTD_P(...) _C7X_DISPATCH(CMPGTD_P, __VA_ARGS__)

thames_encoded asm_CMPGTD_I(thames_unit unit, thames_reg src1_r, int32_t imm, thames_reg dst_r,
                            uint32_t packet_continue);

#define CMPGTD_I_4(unit, src1, imm, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_CMPGTD_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)              \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                       \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define CMPGTD_I_5(unit, src1, imm, dst, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_CMPGTD_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)              \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                       \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define CMPGTD_I(...) _C7X_DISPATCH(CMPGTD_I, __VA_ARGS__)
#endif
