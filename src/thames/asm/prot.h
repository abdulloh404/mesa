/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_PROT_H
#define C7X_PROT_H

#include "asm_types.h"

thames_encoded asm_PROT(uint32_t packet_continue);

#define PROT_0()                (_SLOT_BEGIN(THAMES_INSN_PROT) _SLOT_PC(0))
#define PROT_1(packet_continue) (_SLOT_BEGIN(THAMES_INSN_PROT) _SLOT_PC(packet_continue))
/* PROT() → PROT_0(); zero-arg dispatch not supported by _C7X_VA_NARGS */
#define PROT() PROT_0()
#endif
