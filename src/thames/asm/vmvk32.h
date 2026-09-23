/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VMVK32_H
#define C7X_VMVK32_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VMVK32(thames_unit unit, uint32_t imm, thames_reg dst_r, uint32_t packet_continue);

#define VMVK32_3(unit, imm, dst)                                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VMVK32) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                   \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(3, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VMVK32_4(unit, imm, dst, packet_continue)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VMVK32) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (imm))                                   \
       _SLOT_P(2, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(3, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(packet_continue))
#define VMVK32(...) _C7X_DISPATCH(VMVK32, __VA_ARGS__)
#endif
