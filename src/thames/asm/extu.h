/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_EXTU_H
#define C7X_EXTU_H

#include "asm_types.h"

thames_encoded asm_EXTU(thames_unit unit, thames_reg src_r, uint32_t imm1, uint32_t imm2, thames_reg dst_r,
                        uint32_t packet_continue);

#define EXTU_5(unit, src, imm1, imm2, dst)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_EXTU) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_P(5, (THAMES_REG_##dst).bank)    \
          _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define EXTU_6(unit, src, imm1, imm2, dst, packet_continue)                                                            \
   (_SLOT_BEGIN(THAMES_INSN_EXTU) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_P(5, (THAMES_REG_##dst).bank)    \
          _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define EXTU(...) _C7X_DISPATCH(EXTU, __VA_ARGS__)

#endif /* C7X_EXTU_H */
