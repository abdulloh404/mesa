/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLD4D_H
#define C7X_VLD4D_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VLD4D(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);

#define VLD4D_4(unit, base, offset, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VLD4D) _SLOT_P(0, (THAMES_REG_PASTE(base)).bank) _SLOT_P(1, (THAMES_REG_PASTE(base)).num)  \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(4, (THAMES_REG_PASTE(dst)).num)           \
          _SLOT_PC(0))
#define VLD4D_5(unit, base, offset, dst, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VLD4D) _SLOT_P(0, (THAMES_REG_PASTE(base)).bank) _SLOT_P(1, (THAMES_REG_PASTE(base)).num)  \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(4, (THAMES_REG_PASTE(dst)).num)           \
          _SLOT_PC(packet_continue))
#define VLD4D(...) _C7X_DISPATCH(VLD4D, __VA_ARGS__)

/* Predicated VLD4D — CCEXT0 pred.
 * params[0] = unit (for CCEXT slot mapping). */
#define VLD4D_P_5(pred, unit, base, offset, dst)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VLD4D_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)               \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, (offset)) _SLOT_P(4, (THAMES_REG_##dst).bank)                    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(0))
#define VLD4D_P_6(pred, unit, base, offset, dst, packet_continue)                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VLD4D_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)               \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, (offset)) _SLOT_P(4, (THAMES_REG_##dst).bank)                    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define VLD4D_P(...) _C7X_DISPATCH(VLD4D_P, __VA_ARGS__)

/* VLD4D SA1++ form: VLD4D .D1 *An(SA1++),VBx */
thames_encoded asm_VLD4D_SA1_PI(thames_reg base, thames_reg dst, uint32_t packet_continue);

#define VLD4D_SA1_PI_4(unit, base, sa1, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VLD4D_SA1PI) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)      \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD4D_SA1_PI_5(unit, base, sa1, dst, packet_continue)                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VLD4D_SA1PI) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)      \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define VLD4D_SA1_PI(...) _C7X_DISPATCH(VLD4D_SA1_PI, __VA_ARGS__)
#endif
