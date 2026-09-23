/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLLMV_H
#define C7X_VLLMV_H

#include <stdint.h>
#include "asm_types.h"

/* VLLMV — Vector Long-Long Move (combine two VB into VBL)
 * Format: VLLMV .L2 src1,src2,dst
 * unit is always L2; src1/src2 are VB-bank; dst can be VB or VBL. */
thames_encoded asm_VLLMV(uint32_t src1_num, uint32_t src2_num, uint32_t dst_bank, uint32_t dst_num,
                         uint32_t packet_continue);

#define VLLMV_4(unit, src1, src2, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VLLMV) _SLOT_P(0, (THAMES_REG_##src1).num) _SLOT_P(1, (THAMES_REG_##src2).num)             \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLLMV_5(unit, src1, src2, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VLLMV) _SLOT_P(0, (THAMES_REG_##src1).num) _SLOT_P(1, (THAMES_REG_##src2).num)             \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(packet_continue))
#define VLLMV(...) _C7X_DISPATCH(VLLMV, __VA_ARGS__)

#endif
