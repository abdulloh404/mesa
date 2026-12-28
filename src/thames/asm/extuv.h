/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_EXTUV_H
#define C7X_EXTUV_H

#include "asm_types.h"
#include "vput_common.h"

thames_encoded asm_EXTUV(thames_unit unit, thames_reg src, uint32_t imm1, uint32_t imm2, uint32_t imm3,
                         thames_reg dst_r, uint32_t packet_continue);

#define EXTUV_6(unit, src, imm1, imm2, imm3, dst)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_EXTUV) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_P(5, (imm3))                     \
          _SLOT_P(6, (THAMES_REG_##dst).bank) _SLOT_P(7, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define EXTUV_7(unit, src, imm1, imm2, imm3, dst, packet_continue)                                                     \
   (_SLOT_BEGIN(THAMES_INSN_EXTUV) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_P(5, (imm3))                     \
          _SLOT_P(6, (THAMES_REG_##dst).bank) _SLOT_P(7, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define EXTUV(...) _C7X_DISPATCH(EXTUV, __VA_ARGS__)
#endif
