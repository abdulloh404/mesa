/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ILUTRDHWAB_H
#define C7X_ILUTRDHWAB_H

#include "asm_types.h"

/* ILUTRDHWAB .S2 0, MMA0, dst
 * dst is a VB or VBL register. */
thames_encoded asm_ILUTRDHWAB(thames_reg dst, uint32_t packet_continue);

#define ILUTRDHWAB_1(dst)                                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_ILUTRDHWAB) _SLOT_P(0, (THAMES_REG_##dst).bank) _SLOT_P(1, (THAMES_REG_##dst).num)         \
       _SLOT_PC(0))
#define ILUTRDHWAB_2(dst, packet_continue)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_ILUTRDHWAB) _SLOT_P(0, (THAMES_REG_##dst).bank) _SLOT_P(1, (THAMES_REG_##dst).num)         \
       _SLOT_PC(packet_continue))
#define ILUTRDHWAB(...) _C7X_DISPATCH(ILUTRDHWAB, __VA_ARGS__)

/* Predicated form: the predicate rides the packet CCEXT header; the word is
 * otherwise the plain ILUTRDHWAB.  p[0:1]=dst, p[2:4]=pred. */
#define ILUTRDHWAB_P_2(pred, dst)                                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_ILUTRDHWAB_P) _SLOT_P(0, (THAMES_REG_##dst).bank) _SLOT_P(1, (THAMES_REG_##dst).num)       \
       _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg) _SLOT_PC(0))
#define ILUTRDHWAB_P_3(pred, dst, packet_continue)                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_ILUTRDHWAB_P) _SLOT_P(0, (THAMES_REG_##dst).bank) _SLOT_P(1, (THAMES_REG_##dst).num)       \
       _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg) _SLOT_PC(packet_continue))
#define ILUTRDHWAB_P(...) _C7X_DISPATCH(ILUTRDHWAB_P, __VA_ARGS__)

#endif /* C7X_ILUTRDHWAB_H */
