/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSHRW_H
#define C7X_VSHRW_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VSHRW(thames_unit unit, thames_reg src, uint32_t imm, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VSHRW_VEC(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst,
                             uint32_t packet_continue);
thames_encoded asm_VSHRW_SCALAR(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst,
                                uint32_t packet_continue);

#define VSHRW_4(unit, src, imm, dst)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_VSHRW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)             \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(dst)).bank)              \
          _SLOT_P(5, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSHRW_5(unit, src, imm, dst, pc)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VSHRW) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)             \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (imm)) _SLOT_P(4, (THAMES_REG_PASTE(dst)).bank)              \
          _SLOT_P(5, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSHRW(...) _C7X_DISPATCH(VSHRW, __VA_ARGS__)

/* 3-register form: VSHRW .L{1,1X,2} src,shift,dst */
#define VSHRW_VEC_4(unit, src, shift, dst)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VSHRW_VEC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)         \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSHRW_VEC_5(unit, src, shift, dst, pc)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VSHRW_VEC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)         \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSHRW_VEC(...) _C7X_DISPATCH(VSHRW_VEC, __VA_ARGS__)

#define VSHRW_SCALAR_4(unit, src, shift, dst)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VSHRW_SCALAR) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)      \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VSHRW_SCALAR_5(unit, src, shift, dst, pc)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VSHRW_SCALAR) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)      \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (THAMES_REG_PASTE(shift)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(shift)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                           \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(pc))
#define VSHRW_SCALAR(...) _C7X_DISPATCH(VSHRW_SCALAR, __VA_ARGS__)
#endif
