/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLDDUP4D_H
#define C7X_VLDDUP4D_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VLDDUP4D(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VLDDUP4D_D2(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);

/* VLDDUP4D(unit, base, offset, dst)
 * VLDDUP4D(unit, base, offset, dst, pc)
 * p[0:1]=base, p[2]=offset, p[3:4]=dst */
#define VLDDUP4D_4(unit, base, offset, dst)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP4D) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)         \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLDDUP4D_5(unit, base, offset, dst, pc)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP4D) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)         \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLDDUP4D(...) _C7X_DISPATCH(VLDDUP4D, __VA_ARGS__)

#define VLDDUP4D_D2_4(unit, base, offset, dst)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP4D_D2) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)      \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLDDUP4D_D2_5(unit, base, offset, dst, pc)                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VLDDUP4D_D2) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)      \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLDDUP4D_D2(...) _C7X_DISPATCH(VLDDUP4D_D2, __VA_ARGS__)

#endif
