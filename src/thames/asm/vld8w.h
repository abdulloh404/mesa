/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLD8W_H
#define C7X_VLD8W_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VLD8W(uint32_t base_num, thames_reg vb_r, uint32_t packet_continue);

thames_encoded asm_VLD8W_OFF(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);

/* Offset form: VLD8W .D1 *base(offset),dst */
#define VLD8W_4(unit, base, offset, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VLD8W_OFF) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD8W_5(unit, base, offset, dst, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VLD8W_OFF) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD8W(...) _C7X_DISPATCH(VLD8W, __VA_ARGS__)

#define VLD8W_PI_4(unit, base, sa, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VLD8W) _SLOT_P(0, (THAMES_REG_##base).num) _SLOT_P(1, (THAMES_REG_##dst).bank)             \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD8W_PI_5(unit, base, sa, dst, pc)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_VLD8W) _SLOT_P(0, (THAMES_REG_##base).num) _SLOT_P(1, (THAMES_REG_##dst).bank)             \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD8W_PI(...) _C7X_DISPATCH(VLD8W_PI, __VA_ARGS__)
#define VLD8W_PI_P_5(pred, unit, base, sa, dst)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_VLD8W_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).num)                \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, (pred).num)                   \
          _SLOT_P(5, (pred).neg) _SLOT_PC(0))
#define VLD8W_PI_P_6(pred, unit, base, sa, dst, pc)                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_VLD8W_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).num)                \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, (pred).num)                   \
          _SLOT_P(5, (pred).neg) _SLOT_PC(pc))
#define VLD8W_PI_P(...) _C7X_DISPATCH(VLD8W_PI_P, __VA_ARGS__)
#endif
