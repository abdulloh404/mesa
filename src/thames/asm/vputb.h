/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VPUTB_H
#define C7X_VPUTB_H

#include "asm_types.h"
#include "vput_common.h"

thames_encoded asm_VPUTB(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst, uint32_t packet_continue);

#define VPUTB_4(unit, src, imm, dst)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_VPUTB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VPUTB_5(unit, src, imm, dst, packet_continue)                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_VPUTB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define VPUTB(...) _C7X_DISPATCH(VPUTB, __VA_ARGS__)

/* Predicated VPUTB — CCEXT1 pred (C2) */
#define VPUTB_P_5(pred, unit, src, imm, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VPUTB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(0))
#define VPUTB_P_6(pred, unit, src, imm, dst, packet_continue)                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VPUTB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define VPUTB_P(...) _C7X_DISPATCH(VPUTB_P, __VA_ARGS__)
#endif
