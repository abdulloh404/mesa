/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ILUTINITH_H
#define C7X_ILUTINITH_H

#include "asm_types.h"

/* ILUTINITH .S2X A1,VBL0,0 — all fields fixed except packet-continue. */
thames_encoded asm_ILUTINITH(uint32_t packet_continue);

#define ILUTINITH_0()                (_SLOT_BEGIN(THAMES_INSN_ILUTINITH) _SLOT_PC(0))
#define ILUTINITH_1(packet_continue) (_SLOT_BEGIN(THAMES_INSN_ILUTINITH) _SLOT_PC(packet_continue))
#define ILUTINITH(...)               _C7X_DISPATCH(ILUTINITH, __VA_ARGS__)

#endif /* C7X_ILUTINITH_H */
