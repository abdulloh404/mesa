/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_MVC_H
#define C7X_MVC_H

#include "asm_types.h"

thames_encoded asm_MVC(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue);

#define MVC_3(unit, src, dst)                                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_MVC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)               \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define MVC_4(unit, src, dst, packet_continue)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_MVC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)               \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(packet_continue))
#define MVC(...) _C7X_DISPATCH(MVC, __VA_ARGS__)

/* Predicated MVC — CCEXT1 (unit is C2/S1/S1X) */
#define MVC_P_4(pred, unit, src, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_MVC_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(0))
#define MVC_P_5(pred, unit, src, dst, packet_continue)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_MVC_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define MVC_P(...) _C7X_DISPATCH(MVC_P, __VA_ARGS__)
#endif
