/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VMV_H
#define C7X_VMV_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VMV(thames_unit unit, thames_reg src_r, thames_reg dst_r, uint32_t packet_continue);
thames_encoded asm_VMV_P(thames_unit unit, thames_reg src_r, thames_reg dst_r, thames_pred pred,
                         uint32_t packet_continue);

#define VMV_3(unit, src, dst)                                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VMV) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)               \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VMV_4(unit, src, dst, packet_continue)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VMV) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)               \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank)                                \
          _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(packet_continue))
#define VMV(...) _C7X_DISPATCH(VMV, __VA_ARGS__)

/* Predicated form: VMV holds the predicate inline (no CCEXT word). */
#define VMV_P_4(pred, unit, src, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_VMV_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank) _SLOT_P(    \
      2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) \
       _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(0))
#define VMV_P_5(pred, unit, src, dst, packet_continue)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VMV_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank) _SLOT_P(    \
      2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(4, (THAMES_REG_PASTE(dst)).num) \
       _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define VMV_P(...) _C7X_DISPATCH(VMV_P, __VA_ARGS__)
#endif
