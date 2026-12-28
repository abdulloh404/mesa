/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWALDA_H
#define C7X_HWALDA_H

#include "asm_types.h"
#include "c7x_encoder.h"

thames_encoded asm_HWALDA(thames_unit unit, uint32_t source, uint32_t packet_continue);

#define HWALDA_2(unit, source)                                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_HWALDA) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source) _SLOT_PC(0))
#define HWALDA_3(unit, source, packet_continue)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_HWALDA) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source)              \
       _SLOT_PC(packet_continue))
#define HWALDA(...) _C7X_DISPATCH(HWALDA, __VA_ARGS__)

/* Predicated form: the predicate rides the packet CCEXT header; the word is
 * otherwise the plain HWALDA.  p[0]=unit, p[1]=source, p[2:4]=pred. */
#define HWALDA_P_3(pred, unit, source)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_HWALDA_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source)            \
       _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg) _SLOT_PC(0))
#define HWALDA_P_4(pred, unit, source, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_HWALDA_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source)            \
       _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg) _SLOT_PC(packet_continue))
#define HWALDA_P(...) _C7X_DISPATCH(HWALDA_P, __VA_ARGS__)
#endif
