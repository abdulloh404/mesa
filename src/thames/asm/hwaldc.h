/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWALDC_H
#define C7X_HWALDC_H

#include "asm_types.h"
#include "c7x_encoder.h"

thames_encoded asm_HWALDC(thames_unit unit, uint32_t source, uint32_t packet_continue);

#define HWALDC_2(unit, source)                                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_HWALDC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source) _SLOT_PC(0))
#define HWALDC_3(unit, source, packet_continue)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_HWALDC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_HWALDB_SOURCE_##source)              \
       _SLOT_PC(packet_continue))
#define HWALDC(...) _C7X_DISPATCH(HWALDC, __VA_ARGS__)
#endif
