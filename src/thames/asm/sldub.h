/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_SLDUB_H
#define C7X_SLDUB_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_SLDUB(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset,
                         uint32_t packet_continue);

#define SLDUB_4(unit, base, offset, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_SLDUB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_PC(0))
#define SLDUB_5(unit, base, offset, dst, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_SLDUB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##dst).bank)                  \
       _SLOT_P(2, (THAMES_REG_##dst).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_PC(packet_continue))
#define SLDUB(...) _C7X_DISPATCH(SLDUB, __VA_ARGS__)
#endif
