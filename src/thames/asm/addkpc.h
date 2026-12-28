/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ADDKPC_H
#define C7X_ADDKPC_H

#include "asm_types.h"

thames_encoded asm_ADDKPC(thames_unit unit, uint32_t imm, thames_reg dst_r, uint32_t packet_continue);

#define ADDKPC_3(unit, imm, dst)                                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_ADDKPC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                   \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define ADDKPC_4(unit, imm, dst, packet_continue)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_ADDKPC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                   \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define ADDKPC(...) _C7X_DISPATCH(ADDKPC, __VA_ARGS__)

/* Predicated ADDKPC — CCEXT0 pred */
#define ADDKPC_P_4(pred, unit, imm, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_ADDKPC_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                 \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, (pred).bank)                  \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(0))
#define ADDKPC_P_5(pred, unit, imm, dst, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_ADDKPC_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                 \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, (pred).bank)                  \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(packet_continue))
#define ADDKPC_P(...) _C7X_DISPATCH(ADDKPC_P, __VA_ARGS__)
#endif
