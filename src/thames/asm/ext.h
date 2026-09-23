/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_EXT_H
#define C7X_EXT_H

#include "asm_types.h"

thames_encoded asm_EXT(thames_unit unit, thames_reg src_r, uint32_t imm1, uint32_t imm2, thames_reg dst_r,
                       uint32_t packet_continue);

#define EXT_5(unit, src, imm1, imm2, dst)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_EXT) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_P(5, (THAMES_REG_##dst).bank)    \
          _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define EXT_6(unit, src, imm1, imm2, dst, packet_continue)                                                             \
   (_SLOT_BEGIN(THAMES_INSN_EXT) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_P(5, (THAMES_REG_##dst).bank)    \
          _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define EXT(...) _C7X_DISPATCH(EXT, __VA_ARGS__)

/* Predicated EXT — CCEXT0 pred */
#define EXT_P_6(pred, unit, src, imm1, imm2, dst)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_EXT_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_P(5, (THAMES_REG_##dst).bank)    \
          _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(0))
#define EXT_P_7(pred, unit, src, imm1, imm2, dst, packet_continue)                                                     \
   (_SLOT_BEGIN(THAMES_INSN_EXT_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (imm1)) _SLOT_P(4, (imm2)) _SLOT_P(5, (THAMES_REG_##dst).bank)    \
          _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define EXT_P(...) _C7X_DISPATCH(EXT_P, __VA_ARGS__)
#endif
