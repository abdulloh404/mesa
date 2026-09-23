/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SECLOSE_H
#define C7X_SECLOSE_H

#include "asm_types.h"

thames_encoded asm_SECLOSE(uint32_t se_index, uint32_t packet_continue);

/* SECLOSE(unit, se_index)
 * SECLOSE(unit, se_index, pc) */
#define SECLOSE_2(unit, se_idx)     (_SLOT_BEGIN(THAMES_INSN_SECLOSE) _SLOT_P(0, (se_idx)) _SLOT_PC(0))
#define SECLOSE_3(unit, se_idx, pc) (_SLOT_BEGIN(THAMES_INSN_SECLOSE) _SLOT_P(0, (se_idx)) _SLOT_PC(pc))
#define SECLOSE(...)                _C7X_DISPATCH(SECLOSE, __VA_ARGS__)

#endif
