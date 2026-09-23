/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWAOP_H
#define C7X_HWAOP_H

#include "asm_types.h"
#include "c7x_encoder.h"

/* Shorter aliases for the generated enumerators. */
#define C7X_MMA_A_SOURCE_SELECT_SA0    C7X_MMA_A_SOURCE_SELECT_A_ARF_ROW_SA0
#define C7X_MMA_A_SOURCE_SELECT_SA1    C7X_MMA_A_SOURCE_SELECT_A_ARF_ROW_SA1
#define C7X_MMA_A_SOURCE_SELECT_SA2    C7X_MMA_A_SOURCE_SELECT_A_ARF_ROW_SA2
#define C7X_MMA_A_SOURCE_SELECT_SA3    C7X_MMA_A_SOURCE_SELECT_A_ARF_ROW_SA3
#define C7X_MMA_A_SOURCE_SELECT_SA0ADV C7X_MMA_A_SOURCE_SELECT_A_ARF_ROW_SA0ADV
#define C7X_MMA_A_SOURCE_SELECT_SA1ADV C7X_MMA_A_SOURCE_SELECT_A_ARF_ROW_SA1ADV
#define C7X_MMA_A_SOURCE_SELECT_SA2ADV C7X_MMA_A_SOURCE_SELECT_A_ARF_ROW_SA2ADV
#define C7X_MMA_A_SOURCE_SELECT_SA3ADV C7X_MMA_A_SOURCE_SELECT_A_ARF_ROW_SA3ADV
#define C7X_MMA_A_SOURCE_SELECT_LDA    C7X_MMA_A_SOURCE_SELECT_A_LDA

thames_encoded asm_HWAOP(thames_unit unit, uint32_t a_source_select, uint32_t packet_continue);

#define HWAOP_2(unit, src)                                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_HWAOP) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_A_SOURCE_SELECT_##src) _SLOT_PC(0))
#define HWAOP_3(unit, src, packet_continue)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_HWAOP) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_A_SOURCE_SELECT_##src)            \
       _SLOT_PC(packet_continue))
#define HWAOP(...) _C7X_DISPATCH(HWAOP, __VA_ARGS__)

/* Predicated form: the predicate rides the packet CCEXT header; the word is
 * otherwise the plain HWAOP.  p[0]=unit, p[1]=src, p[2:4]=pred. */
#define HWAOP_P_3(pred, unit, src)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_HWAOP_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_A_SOURCE_SELECT_##src)          \
       _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg) _SLOT_PC(0))
#define HWAOP_P_4(pred, unit, src, packet_continue)                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_HWAOP_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_A_SOURCE_SELECT_##src)          \
       _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg) _SLOT_PC(packet_continue))
#define HWAOP_P(...) _C7X_DISPATCH(HWAOP_P, __VA_ARGS__)
#endif
