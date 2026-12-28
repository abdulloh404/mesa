/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_MVDLY2_H
#define C7X_MVDLY2_H

#include "asm_types.h"

thames_encoded asm_MVDLY2(thames_unit unit, thames_reg src_r, thames_reg dst_r, uint32_t packet_continue);

#define MVDLY2_3(unit, src, dst)                                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_MVDLY2) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(        \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define MVDLY2_4(unit, src, dst, packet_continue)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_MVDLY2) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_PC(packet_continue))
#define MVDLY2(...) _C7X_DISPATCH(MVDLY2, __VA_ARGS__)

#endif
