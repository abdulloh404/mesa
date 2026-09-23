/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLMBD1D_H
#define C7X_VLMBD1D_H

#include "asm_types.h"

thames_encoded asm_VLMBD1D(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue);

/* VLMBD1D(unit, scalar_src, VBLn) */
#define VLMBD1D_3(unit, src, dst)                                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VLMBD1D) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(       \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLMBD1D_4(unit, src, dst, packet_continue)                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VLMBD1D) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_PC(packet_continue))
#define VLMBD1D(...) _C7X_DISPATCH(VLMBD1D, __VA_ARGS__)
#endif
