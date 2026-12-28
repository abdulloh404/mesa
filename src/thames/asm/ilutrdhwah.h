/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ILUTRDHWAH_H
#define C7X_ILUTRDHWAH_H

#include "asm_types.h"

/* ILUTRDHWAH .S2 0, MMA0, dst
 * dst is a VB or VBL register. */
thames_encoded asm_ILUTRDHWAH(thames_reg dst, uint32_t packet_continue);

#define ILUTRDHWAH_1(dst)                                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_ILUTRDHWAH) _SLOT_P(0, (THAMES_REG_##dst).bank) _SLOT_P(1, (THAMES_REG_##dst).num)         \
       _SLOT_PC(0))
#define ILUTRDHWAH_2(dst, packet_continue)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_ILUTRDHWAH) _SLOT_P(0, (THAMES_REG_##dst).bank) _SLOT_P(1, (THAMES_REG_##dst).num)         \
       _SLOT_PC(packet_continue))
#define ILUTRDHWAH(...) _C7X_DISPATCH(ILUTRDHWAH, __VA_ARGS__)

#endif /* C7X_ILUTRDHWAH_H */
