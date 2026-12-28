/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VST32B_H
#define C7X_VST32B_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VST32B(thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue);
thames_encoded asm_VST32B_PI(thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue);
thames_encoded asm_VST32B_SA(thames_reg src, thames_reg base_r, uint32_t packet_continue);

#define VST32B_4(unit, src, base, offset)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VST32B) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)             \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(0))
#define VST32B_5(unit, src, base, offset, pc)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VST32B) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)             \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(pc))
#define VST32B(...) _C7X_DISPATCH(VST32B, __VA_ARGS__)
#define VST32B_SA_3(unit, src, base)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_VST32B_SA) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)          \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_PC(0))
#define VST32B_SA_4(unit, src, base, pc)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VST32B_SA) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)          \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_PC(pc))
#define VST32B_SA(...) _C7X_DISPATCH(VST32B_SA, __VA_ARGS__)
/* Predicated SA form: the predicate rides the packet CCEXT header; the word is
 * otherwise the plain VST32B_SA.  p[0:1]=src, p[2:3]=base, p[4:6]=pred.  The
 * functional unit (.D2) is resolved by thames_slot_unit, since params[0] is the
 * source bank, not a unit. */
#define VST32B_SA_P_4(pred, unit, src, base)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VST32B_SA_P) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)        \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (pred).bank)                \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(0))
#define VST32B_SA_P_5(pred, unit, src, base, pc)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VST32B_SA_P) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)        \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (pred).bank)                \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(pc))
#define VST32B_SA_P(...) _C7X_DISPATCH(VST32B_SA_P, __VA_ARGS__)
#define VST32B_PI_4(unit, src, base, offset)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VST32B_PI) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)          \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(0))
#define VST32B_PI_5(unit, src, base, offset, pc)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VST32B_PI) _SLOT_P(0, (THAMES_REG_##src).bank) _SLOT_P(1, (THAMES_REG_##src).num)          \
       _SLOT_P(2, (THAMES_REG_##base).bank) _SLOT_P(3, (THAMES_REG_##base).num) _SLOT_P(4, (offset)) _SLOT_PC(pc))
#define VST32B_PI(...) _C7X_DISPATCH(VST32B_PI, __VA_ARGS__)
#endif
