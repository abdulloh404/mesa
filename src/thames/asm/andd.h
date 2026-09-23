/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ANDD_H
#define C7X_ANDD_H

#include "asm_types.h"

thames_encoded asm_ANDD(thames_unit unit, thames_reg src_r, uint32_t imm, thames_reg dst_r, uint32_t packet_continue);

#define ANDD_4(unit, src, imm, dst)                                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_ANDD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define ANDD_5(unit, src, imm, dst, packet_continue)                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_ANDD) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##dst).bank)                        \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define ANDD(...) _C7X_DISPATCH(ANDD, __VA_ARGS__)
#endif
