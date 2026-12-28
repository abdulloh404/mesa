/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSHLW_H
#define C7X_VSHLW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VSHLW(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VSHLW_I(thames_unit unit, thames_reg src, uint32_t imm, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VSHLW_SCALAR(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst,
                                uint32_t packet_continue);

#define VSHLW_VEC_4(unit, src, shift, dst)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VSHLW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)             \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSHLW_VEC_5(unit, src, shift, dst, pc)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VSHLW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)             \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSHLW_VEC(...) _C7X_DISPATCH(VSHLW_VEC, __VA_ARGS__)

/* Predicated VSHLW_VEC — CCEXT0 pred */
#define VSHLW_VEC_P_5(pred, unit, src, shift, dst)                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VSHLW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num)                    \
                _SLOT_P(9, (pred).neg) _SLOT_PC(0))
#define VSHLW_VEC_P_6(pred, unit, src, shift, dst, pc)                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VSHLW_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_P(7, (pred).bank) _SLOT_P(8, (pred).num)                    \
                _SLOT_P(9, (pred).neg) _SLOT_PC(pc))
#define VSHLW_VEC_P(...) _C7X_DISPATCH(VSHLW_VEC_P, __VA_ARGS__)

#define VSHLW_SCALAR_4(unit, src, shift, dst)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VSHLW_SCALAR) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)      \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSHLW_SCALAR_5(unit, src, shift, dst, pc)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VSHLW_SCALAR) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)      \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSHLW_SCALAR(...) _C7X_DISPATCH(VSHLW_SCALAR, __VA_ARGS__)

/* VSHLW_I(unit, src, imm, dst), with the count an immediate.  Unit .L2. */
#define VSHLW_I_4(unit, src, imm, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VSHLW_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(dst)).bank)              \
          _SLOT_P(5, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSHLW_I_5(unit, src, imm, dst, pc)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VSHLW_I) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(dst)).bank)              \
          _SLOT_P(5, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSHLW_I(...) _C7X_DISPATCH(VSHLW_I, __VA_ARGS__)

#endif
