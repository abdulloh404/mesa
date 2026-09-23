/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_MVKU32_H
#define C7X_MVKU32_H

#include "asm_types.h"

thames_encoded asm_MVKU32(thames_unit unit, uint32_t imm, thames_reg dst_r, uint32_t packet_continue);
thames_encoded asm_MVKU32_P(thames_unit unit, uint32_t imm, thames_reg dst_r, thames_pred pred,
                            uint32_t packet_continue);

#define MVKU32_3(unit, imm, dst)                                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_MVKU32) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                   \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(3, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define MVKU32_4(unit, imm, dst, packet_continue)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_MVKU32) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                   \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(3, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(packet_continue))
#define MVKU32(...) _C7X_DISPATCH(MVKU32, __VA_ARGS__)
/* MVKU32_P: p[0]=unit, p[1]=imm, p[2:3]=dst, p[4:6]=pred */
#define MVKU32_P_4(pred, unit, imm, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_MVKU32_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                 \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, (pred).bank)                  \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(0))
#define MVKU32_P_5(pred, unit, imm, dst, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_MVKU32_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                 \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_P(4, (pred).bank)                  \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(packet_continue))
#define MVKU32_P(...) _C7X_DISPATCH(MVKU32_P, __VA_ARGS__)
#endif
