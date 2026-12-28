/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VHLMV_H
#define C7X_VHLMV_H

#include <stdint.h>
#include "asm_types.h"

/* VHLMV — Vector High-Long Move (VB or VBM or VBL destination)
 * Format: VHLMV .S2 src1,src2,dst
 * unit is always S2; src1/src2 are VB-bank; dst can be VB, VBM or VBL. */
thames_encoded asm_VHLMV(uint32_t src1_num, uint32_t src2_num, uint32_t dst_bank, uint32_t dst_num,
                         uint32_t packet_continue);

#define VHLMV_4(unit, src1, src2, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VHLMV) _SLOT_P(0, (THAMES_REG_##src1).num) _SLOT_P(1, (THAMES_REG_##src2).num)             \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VHLMV_5(unit, src1, src2, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VHLMV) _SLOT_P(0, (THAMES_REG_##src1).num) _SLOT_P(1, (THAMES_REG_##src2).num)             \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define VHLMV(...) _C7X_DISPATCH(VHLMV, __VA_ARGS__)

#endif
