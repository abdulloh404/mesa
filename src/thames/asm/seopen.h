/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SEOPEN_H
#define C7X_SEOPEN_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_SEOPEN(thames_unit unit, thames_reg addr_reg, uint32_t immediate, thames_reg cucr_pair,
                          uint32_t packet_continue);

/* SEOPEN(unit, addr_reg, imm, cucr_pair)
 * SEOPEN(unit, addr_reg, imm, cucr_pair, pc)
 * p[0]=unit, p[1:2]=addr_reg, p[3]=imm, p[4:5]=cucr_pair */
#define SEOPEN_4(unit, addr, imm, cucr)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_SEOPEN) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(addr)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(addr)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(cucr)).bank)            \
          _SLOT_P(5, (THAMES_REG_PASTE(cucr)).num) _SLOT_PC(0))
#define SEOPEN_5(unit, addr, imm, cucr, pc)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_SEOPEN) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(addr)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(addr)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(cucr)).bank)            \
          _SLOT_P(5, (THAMES_REG_PASTE(cucr)).num) _SLOT_PC(pc))
#define SEOPEN(...) _C7X_DISPATCH(SEOPEN, __VA_ARGS__)

/* SEOPEN_P(pred, unit, addr_reg, imm, cucr_pair)
 * SEOPEN_P(pred, unit, addr_reg, imm, cucr_pair, pc)
 * p[0]=unit, p[1:2]=addr_reg, p[3]=imm, p[4:5]=cucr_pair, p[6:8]=pred */
#define SEOPEN_P_5(pred, unit, addr, imm, cucr)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_SEOPEN_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##addr).bank)              \
       _SLOT_P(2, (THAMES_REG_##addr).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##cucr).bank)                      \
          _SLOT_P(5, (THAMES_REG_##cucr).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)    \
             _SLOT_PC(0))
#define SEOPEN_P_6(pred, unit, addr, imm, cucr, pc)                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_SEOPEN_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##addr).bank)              \
       _SLOT_P(2, (THAMES_REG_##addr).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_##cucr).bank)                      \
          _SLOT_P(5, (THAMES_REG_##cucr).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)    \
             _SLOT_PC(pc))
#define SEOPEN_P(...) _C7X_DISPATCH(SEOPEN_P, __VA_ARGS__)

#endif
