/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_STH_H
#define C7X_STH_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_STH(thames_unit unit, thames_reg src_r, thames_reg base_r, uint32_t offset,
                       uint32_t packet_continue);

#define STH_4(unit, src, base, offset)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_STH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_PC(0))
#define STH_5(unit, src, base, offset, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_STH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                    \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (offset)) _SLOT_PC(packet_continue))
#define STH(...) _C7X_DISPATCH(STH, __VA_ARGS__)

/* Register D-offset: STH_DR(unit, src, base, dreg) */
thames_encoded asm_STH_DR(thames_unit unit, thames_reg src_r, thames_reg base_r, uint32_t index_D_num,
                          uint32_t packet_continue);
#define STH_DR_4(unit, src, base, dreg)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_STH_DR) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (THAMES_REG_##dreg).num) _SLOT_PC(0))
#define STH_DR_5(unit, src, base, dreg, pc)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_STH_DR) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                 \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##base).bank) _SLOT_P(4, (THAMES_REG_##base).num)     \
          _SLOT_P(5, (THAMES_REG_##dreg).num) _SLOT_PC(pc))
#define STH_DR(...) _C7X_DISPATCH(STH_DR, __VA_ARGS__)
#endif
