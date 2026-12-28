/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_MV_H
#define C7X_MV_H

#include "asm_types.h"

thames_encoded asm_MV(thames_unit unit, thames_reg src_r, thames_reg dst_r, uint32_t packet_continue);
thames_encoded asm_MV_P(thames_unit unit, thames_reg src_r, thames_reg dst_r, thames_pred pred,
                        uint32_t packet_continue);

#define MV_3(unit, src, dst)                                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_MV) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(            \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define MV_4(unit, src, dst, packet_continue)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_MV) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                     \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_PC(packet_continue))
#define MV(...) _C7X_DISPATCH(MV, __VA_ARGS__)
/* MV_P: p[0]=unit, p[1:2]=src, p[3:4]=dst, p[5:7]=pred */
#define MV_P_4(pred, unit, src, dst)                                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_MV_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(0))
#define MV_P_5(pred, unit, src, dst, packet_continue)                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_MV_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                   \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_P(5, (pred).bank) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define MV_P(...) _C7X_DISPATCH(MV_P, __VA_ARGS__)
#endif
