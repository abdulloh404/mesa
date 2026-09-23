/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_RET_H
#define C7X_RET_H

#include "asm_types.h"

thames_encoded asm_RET(thames_unit unit);

#define RET(unit) (_SLOT_BEGIN(THAMES_INSN_RET) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(0))
#endif
