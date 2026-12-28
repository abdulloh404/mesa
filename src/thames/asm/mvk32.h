/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_MVK32_H
#define C7X_MVK32_H

#include "asm_types.h"

thames_encoded asm_MVK32(thames_unit unit, int64_t imm, thames_reg dst_r, uint32_t predicated, thames_pred pred,
                         uint32_t packet_continue);

#define MVK32_3(unit, imm, dst)                                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_MVK32) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                    \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, 0) _SLOT_P(5, 0)              \
          _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_PC(0))
#define MVK32_4(unit, imm, dst, packet_continue)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_MVK32) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                    \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, 0) _SLOT_P(5, 0)              \
          _SLOT_P(6, 0) _SLOT_P(7, 0) _SLOT_PC(packet_continue))
#define MVK32(...) _C7X_DISPATCH(MVK32, __VA_ARGS__)
#define MVK32_P_4(pred, unit, imm, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_MVK32) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                    \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, 1) _SLOT_P(5, (pred).bank)    \
          _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(0))
#define MVK32_P_5(pred, unit, imm, dst, packet_continue)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_MVK32) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                    \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, 1) _SLOT_P(5, (pred).bank)    \
          _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define MVK32_P(...) _C7X_DISPATCH(MVK32_P, __VA_ARGS__)
#endif
