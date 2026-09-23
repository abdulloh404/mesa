/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLDDUP32B_H
#define C7X_VLDDUP32B_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VLDDUP32B(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VLDDUP32B_D2(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);

#define VLDDUP32B_4(unit, base, offset, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP32B) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLDDUP32B_5(unit, base, offset, dst, pc)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP32B) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLDDUP32B(...) _C7X_DISPATCH(VLDDUP32B, __VA_ARGS__)

#define VLDDUP32B_D2_4(unit, base, offset, dst)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP32B_D2) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)     \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLDDUP32B_D2_5(unit, base, offset, dst, pc)                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP32B_D2) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)     \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLDDUP32B_D2(...) _C7X_DISPATCH(VLDDUP32B_D2, __VA_ARGS__)

/* Predicated VLDDUP32B — CCEXT0 pred.
 * params[0] = unit (for CCEXT slot mapping). */
#define VLDDUP32B_P_5(pred, unit, base, offset, dst)                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP32B_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)           \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, (offset)) _SLOT_P(4, (THAMES_REG_##dst).bank)                    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(0))
#define VLDDUP32B_P_6(pred, unit, base, offset, dst, pc)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP32B_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)           \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, (offset)) _SLOT_P(4, (THAMES_REG_##dst).bank)                    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(pc))
#define VLDDUP32B_P(...) _C7X_DISPATCH(VLDDUP32B_P, __VA_ARGS__)
#endif
