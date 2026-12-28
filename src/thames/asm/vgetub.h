/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VGETUB_H
#define C7X_VGETUB_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VGETUB(uint32_t cucr_index, uint32_t imm, thames_reg dst, uint32_t packet_continue);

#define VGETUB_4(unit, cucr, imm, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VGETUB) _SLOT_P(0, (THAMES_REG_##cucr).num) _SLOT_P(1, (imm))                              \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VGETUB_5(unit, cucr, imm, dst, pc)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VGETUB) _SLOT_P(0, (THAMES_REG_##cucr).num) _SLOT_P(1, (imm))                              \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VGETUB(...) _C7X_DISPATCH(VGETUB, __VA_ARGS__)

/* Predicated VGETUB — CCEXT1 pred (C2 unit) */
#define VGETUB_P_5(pred, unit, cucr, imm, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VGETUB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##cucr).num)               \
       _SLOT_P(2, (imm)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)                        \
          _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(0))
#define VGETUB_P_6(pred, unit, cucr, imm, dst, pc)                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VGETUB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##cucr).num)               \
       _SLOT_P(2, (imm)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)                        \
          _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(pc))
#define VGETUB_P(...) _C7X_DISPATCH(VGETUB_P, __VA_ARGS__)
#endif
