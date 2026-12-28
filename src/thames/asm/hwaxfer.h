/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWAXFER_H
#define C7X_HWAXFER_H

#include "asm_types.h"
#include "c7x_encoder.h"

/* The assembly spells this source CMAT. */
#ifndef C7X_MMA_XFER_SRC_CMAT
#define C7X_MMA_XFER_SRC_CMAT C7X_MMA_XFER_SRC_C
#endif

thames_encoded asm_HWAXFER(thames_unit unit, uint32_t xfer_src, uint32_t packet_continue);

#ifndef MMA_ANY
#define MMA_ANY 0x0u
#endif
#define HWAXFER_2(unit, src)                                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_HWAXFER) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_XFER_SRC_##src) _SLOT_PC(0))
#define HWAXFER_3(unit, src, mma)                                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_HWAXFER) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_XFER_SRC_##src) _SLOT_PC(0))
#define HWAXFER_4(unit, src, mma, packet_continue)                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_HWAXFER) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_XFER_SRC_##src)                 \
       _SLOT_PC(packet_continue))
#define HWAXFER(...) _C7X_DISPATCH(HWAXFER, __VA_ARGS__)
#endif
