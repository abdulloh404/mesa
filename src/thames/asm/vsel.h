/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VSEL_H
#define C7X_VSEL_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VSEL(thames_reg pred, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

/* VSEL pred,src1,src2,dst
 * Slot layout: p[0-1]=pred, p[2-3]=src1, p[4-5]=src2, p[6-7]=dst */
#define VSEL_4(pred, src1, src2, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_VSEL) _SLOT_P(0, (THAMES_REG_##pred).bank) _SLOT_P(1, (THAMES_REG_##pred).num)             \
       _SLOT_P(2, (THAMES_REG_##src1).bank) _SLOT_P(3, (THAMES_REG_##src1).num) _SLOT_P(4, (THAMES_REG_##src2).bank)   \
          _SLOT_P(5, (THAMES_REG_##src2).num) _SLOT_P(6, (THAMES_REG_##dst).bank) _SLOT_P(7, (THAMES_REG_##dst).num)   \
             _SLOT_PC(0))
#define VSEL_5(pred, src1, src2, dst, pc)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VSEL) _SLOT_P(0, (THAMES_REG_##pred).bank) _SLOT_P(1, (THAMES_REG_##pred).num)             \
       _SLOT_P(2, (THAMES_REG_##src1).bank) _SLOT_P(3, (THAMES_REG_##src1).num) _SLOT_P(4, (THAMES_REG_##src2).bank)   \
          _SLOT_P(5, (THAMES_REG_##src2).num) _SLOT_P(6, (THAMES_REG_##dst).bank) _SLOT_P(7, (THAMES_REG_##dst).num)   \
             _SLOT_PC(pc))
#define VSEL(...) _C7X_DISPATCH(VSEL, __VA_ARGS__)

#endif
