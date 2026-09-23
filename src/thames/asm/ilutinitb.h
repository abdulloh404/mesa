/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ILUTINITB_H
#define C7X_ILUTINITB_H

#include "asm_types.h"

/* ILUTINITB .S2/.S2X src,VBL0,0
 * src is an A, B or BL scalar register; its bank selects the unit side. */
thames_encoded asm_ILUTINITB(thames_reg src, uint32_t packet_continue);

#define ILUTINITB_1(src)                                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_ILUTINITB) _SLOT_P(0, (THAMES_REG_PASTE(src)).bank)                                        \
       _SLOT_P(1, (THAMES_REG_PASTE(src)).num) _SLOT_PC(0))
#define ILUTINITB_2(src, packet_continue)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_ILUTINITB) _SLOT_P(0, (THAMES_REG_PASTE(src)).bank)                                        \
       _SLOT_P(1, (THAMES_REG_PASTE(src)).num) _SLOT_PC(packet_continue))
#define ILUTINITB(...) _C7X_DISPATCH(ILUTINITB, __VA_ARGS__)

/* Predicated form: the predicate rides the packet CCEXT header; the word is
 * otherwise the plain ILUTINITB.  p[0:1]=src (keeps the unit-side selector at
 * params[0], as the unpredicated form does), p[2:4]=pred. */
#define ILUTINITB_P_2(pred, src)                                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_ILUTINITB_P) _SLOT_P(0, (THAMES_REG_PASTE(src)).bank)                                      \
       _SLOT_P(1, (THAMES_REG_PASTE(src)).num) _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg)   \
          _SLOT_PC(0))
#define ILUTINITB_P_3(pred, src, packet_continue)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_ILUTINITB_P) _SLOT_P(0, (THAMES_REG_PASTE(src)).bank)                                      \
       _SLOT_P(1, (THAMES_REG_PASTE(src)).num) _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg)   \
          _SLOT_PC(packet_continue))
#define ILUTINITB_P(...) _C7X_DISPATCH(ILUTINITB_P, __VA_ARGS__)

#endif /* C7X_ILUTINITB_H */
