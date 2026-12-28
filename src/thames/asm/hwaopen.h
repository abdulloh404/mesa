/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWAOPEN_H
#define C7X_HWAOPEN_H

#include "asm_types.h"
#include "c7x_encoder.h"

thames_encoded asm_HWAOPEN(thames_unit unit, thames_reg op1, thames_reg op2, uint32_t imm, uint32_t packet_continue,
                           uint32_t predicated);

#define HWAOPEN_5(unit, op1, op2, imm, op4)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPEN) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(op1)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(op1)).num) _SLOT_P(3, (THAMES_REG_PASTE(op2)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(op2)).num) _SLOT_P(5, (imm)) _SLOT_PC(0))
#define HWAOPEN_6(unit, op1, op2, imm, op4, packet_continue)                                                           \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPEN) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(op1)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(op1)).num) _SLOT_P(3, (THAMES_REG_PASTE(op2)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(op2)).num) _SLOT_P(5, (imm)) _SLOT_PC(packet_continue))
#define HWAOPEN(...) _C7X_DISPATCH(HWAOPEN, __VA_ARGS__)
#define HWAOPEN_P_6(pred, unit, op1, op2, imm, op4)                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPEN_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##op1).bank)              \
       _SLOT_P(2, (THAMES_REG_##op1).num) _SLOT_P(3, (THAMES_REG_##op2).bank) _SLOT_P(4, (THAMES_REG_##op2).num)       \
          _SLOT_P(5, (imm)) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(0))
#define HWAOPEN_P_7(pred, unit, op1, op2, imm, op4, packet_continue)                                                   \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPEN_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##op1).bank)              \
       _SLOT_P(2, (THAMES_REG_##op1).num) _SLOT_P(3, (THAMES_REG_##op2).bank) _SLOT_P(4, (THAMES_REG_##op2).num)       \
          _SLOT_P(5, (imm)) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define HWAOPEN_P(...) _C7X_DISPATCH(HWAOPEN_P, __VA_ARGS__)
#endif
