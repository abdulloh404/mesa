/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_MVK64_H
#define C7X_MVK64_H

#include "asm_types.h"

thames_encoded asm_MVK64(thames_unit unit, uint64_t imm, thames_reg dst_r, uint32_t packet_continue);

#define MVK64_3(unit, imm, dst)                                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_MVK64) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (int64_t)(imm))                           \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define MVK64_4(unit, imm, dst, packet_continue)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_MVK64) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (int64_t)(imm))                           \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define MVK64(...) _C7X_DISPATCH(MVK64, __VA_ARGS__)

#define MVK64_P_4(pred, unit, imm, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_MVK64_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (int64_t)(imm))                         \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, (pred).num)                   \
          _SLOT_P(5, (pred).neg) _SLOT_PC(0))
#define MVK64_P_5(pred, unit, imm, dst, packet_continue)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_MVK64_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (int64_t)(imm))                         \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, (pred).num)                   \
          _SLOT_P(5, (pred).neg) _SLOT_PC(packet_continue))
#define MVK64_P(...) _C7X_DISPATCH(MVK64_P, __VA_ARGS__)

#endif
