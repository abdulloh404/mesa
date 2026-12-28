/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWAXFERH_H
#define C7X_HWAXFERH_H

#include "asm_types.h"
#include "c7x_encoder.h"

/* The assembly spells this source CMAT. */
#ifndef C7X_MMA_XFER_SRC_CMAT
#define C7X_MMA_XFER_SRC_CMAT C7X_MMA_XFER_SRC_C
#endif

thames_encoded asm_HWAXFERH(thames_unit unit, uint32_t xfer_src, uint32_t psa_num, uint32_t advance,
                            uint32_t packet_continue);

#define HWAXFERH_4(unit, src, psa_num, advance)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_HWAXFERH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_XFER_SRC_##src)                \
       _SLOT_P(2, (psa_num)) _SLOT_P(3, (advance)) _SLOT_PC(0))
#define HWAXFERH_5(unit, src, psa_num, advance, packet_continue)                                                       \
   (_SLOT_BEGIN(THAMES_INSN_HWAXFERH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_XFER_SRC_##src)                \
       _SLOT_P(2, (psa_num)) _SLOT_P(3, (advance)) _SLOT_PC(packet_continue))
#define HWAXFERH(...) _C7X_DISPATCH(HWAXFERH, __VA_ARGS__)
#endif
