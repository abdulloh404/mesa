/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWALDB_H
#define C7X_HWALDB_H

#include "asm_types.h"
#include "c7x_encoder.h"

/* The generated enum only defines VBL0=0, VBL1=1, SE0=28, SE0PP=30,
 * SE1PP=31.  asm_HWALDB reads the source as a small integer whose range
 * names the bank: VBLn = n (< 16), VBn = 32 + n, VBMn = 48 + n.  VB uses a
 * per-unit base constant and VBM (the .N2 sub-bank) a further bit; both are
 * built by hand in asm_HWALDB rather than through the c7x_encode_hwaldb
 * source field. */
#define C7X_HWALDB_SOURCE_VBL2 2
#define C7X_HWALDB_SOURCE_VBL3 3
#define C7X_HWALDB_SOURCE_VBL4 4
#define C7X_HWALDB_SOURCE_VBL5 5
#define C7X_HWALDB_SOURCE_VBL6 6
#define C7X_HWALDB_SOURCE_VBL7 7
#define C7X_HWALDB_SOURCE_VB0  32
#define C7X_HWALDB_SOURCE_VB1  33
#define C7X_HWALDB_SOURCE_VB2  34
#define C7X_HWALDB_SOURCE_VB3  35
#define C7X_HWALDB_SOURCE_VB4  36
#define C7X_HWALDB_SOURCE_VB5  37
#define C7X_HWALDB_SOURCE_VB6  38
#define C7X_HWALDB_SOURCE_VB7  39
#define C7X_HWALDB_SOURCE_VB8  40
#define C7X_HWALDB_SOURCE_VB9  41
#define C7X_HWALDB_SOURCE_VB10 42
#define C7X_HWALDB_SOURCE_VB11 43
#define C7X_HWALDB_SOURCE_VB12 44
#define C7X_HWALDB_SOURCE_VB13 45
#define C7X_HWALDB_SOURCE_VB14 46
#define C7X_HWALDB_SOURCE_VB15 47
#define C7X_HWALDB_SOURCE_VBM0 48
#define C7X_HWALDB_SOURCE_VBM1 49
#define C7X_HWALDB_SOURCE_VBM2 50
#define C7X_HWALDB_SOURCE_VBM3 51
#define C7X_HWALDB_SOURCE_VBM4 52
#define C7X_HWALDB_SOURCE_VBM5 53
#define C7X_HWALDB_SOURCE_VBM6 54

thames_encoded asm_HWALDB(thames_unit unit, uint32_t source, uint32_t packet_continue);

#define HWALDB_2(unit, source)                                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_HWALDB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source) _SLOT_PC(0))
#define HWALDB_3(unit, source, packet_continue)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_HWALDB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source)              \
       _SLOT_PC(packet_continue))
#define HWALDB(...) _C7X_DISPATCH(HWALDB, __VA_ARGS__)

/* Predicated form: the predicate rides the CCEXT1 word the .N2 unit uses. */
#define HWALDB_P_3(pred, unit, source)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_HWALDB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source)            \
       _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg) _SLOT_PC(0))
#define HWALDB_P_4(pred, unit, source, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_HWALDB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source)            \
       _SLOT_P(2, (pred).bank) _SLOT_P(3, (pred).num) _SLOT_P(4, (pred).neg) _SLOT_PC(packet_continue))
#define HWALDB_P(...) _C7X_DISPATCH(HWALDB_P, __VA_ARGS__)
#endif
