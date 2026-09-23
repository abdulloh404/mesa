/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSHRM1B_H
#define C7X_VSHRM1B_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VSHRM1B(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst,
                           uint32_t packet_continue);

/* VSHRM1B, VSHRM2B and VSHRM4B are one encoding with a stride field:
 * 0 for the 1-byte form, 1 for 2 bytes, 2 for 4. */
thames_encoded thames_vshrm_encode(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t stride,
                                   uint32_t packet_continue);

#define VSHRM1B_4(unit, src, shift, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VSHRM1B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))

#define VSHRM1B_5(unit, src, shift, dst, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VSHRM1B) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(pc))

#define VSHRM1B(...) _C7X_DISPATCH(VSHRM1B, __VA_ARGS__)

/* Predicated form: the predicate rides the CCEXT1 word the .C2 unit uses. */
#define VSHRM1B_P_5(pred, unit, src, shift, dst)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VSHRM1B_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)              \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define VSHRM1B_P_6(pred, unit, src, shift, dst, pc)                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_VSHRM1B_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)              \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##shift).bank) _SLOT_P(4, (THAMES_REG_##shift).num)   \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_P(7, (pred).bank)               \
             _SLOT_P(8, (pred).num) _SLOT_P(9, (pred).neg) _SLOT_PC(pc))
#define VSHRM1B_P(...) _C7X_DISPATCH(VSHRM1B_P, __VA_ARGS__)

#endif
