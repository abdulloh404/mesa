/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_PROTCLR_H
#define C7X_PROTCLR_H

#include "asm_types.h"

thames_encoded asm_PROTCLR(void);

#define PROTCLR() (_SLOT_BEGIN(THAMES_INSN_PROTCLR) _SLOT_PC(0))
#endif
