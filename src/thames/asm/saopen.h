/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SAOPEN_H
#define C7X_SAOPEN_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_SAOPEN(thames_reg cucr_pair, uint32_t sa_index, uint32_t packet_continue);
thames_encoded asm_SAOPEN_VBM0(uint32_t sa_index, uint32_t packet_continue);

#define SAOPEN_3(unit, cucr, sa)                                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_SAOPEN) _SLOT_P(0, (THAMES_REG_PASTE(cucr)).bank) _SLOT_P(1, (THAMES_REG_PASTE(cucr)).num) \
       _SLOT_P(2, (sa)) _SLOT_PC(0))
#define SAOPEN_4(unit, cucr, sa, pc)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_SAOPEN) _SLOT_P(0, (THAMES_REG_PASTE(cucr)).bank) _SLOT_P(1, (THAMES_REG_PASTE(cucr)).num) \
       _SLOT_P(2, (sa)) _SLOT_PC(pc))
#define SAOPEN(...) _C7X_DISPATCH(SAOPEN, __VA_ARGS__)

#define SAOPEN_VBM0_2(unit, sa)     (_SLOT_BEGIN(THAMES_INSN_SAOPEN_VBM0) _SLOT_P(0, (sa)) _SLOT_PC(0))
#define SAOPEN_VBM0_3(unit, sa, pc) (_SLOT_BEGIN(THAMES_INSN_SAOPEN_VBM0) _SLOT_P(0, (sa)) _SLOT_PC(pc))
#define SAOPEN_VBM0(...)            _C7X_DISPATCH(SAOPEN_VBM0, __VA_ARGS__)

#define SAOPEN_P_4(pred, unit, cucr, sa)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_SAOPEN_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##cucr).bank)              \
       _SLOT_P(2, (THAMES_REG_##cucr).num) _SLOT_P(3, (sa)) _SLOT_P(4, (pred).num) _SLOT_P(5, (pred).neg) _SLOT_PC(0))
#define SAOPEN_P_5(pred, unit, cucr, sa, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_SAOPEN_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##cucr).bank) _SLOT_P(     \
      2, (THAMES_REG_##cucr).num) _SLOT_P(3, (sa)) _SLOT_P(4, (pred).num) _SLOT_P(5, (pred).neg) _SLOT_PC(pc))
#define SAOPEN_P(...) _C7X_DISPATCH(SAOPEN_P, __VA_ARGS__)
#endif
