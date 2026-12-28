/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWALDBC_H
#define C7X_HWALDBC_H

#include "asm_types.h"

thames_encoded asm_HWALDBC(thames_unit unit, uint32_t dst_vbl, uint32_t src_vbl, uint32_t packet_continue);
thames_encoded asm_HWALDBC_VBL_SE(thames_unit unit, uint32_t dst_vbl, uint32_t se_idx, uint32_t packet_continue);
thames_encoded asm_HWALDBC_SE_VBL(thames_unit unit, uint32_t se_idx, uint32_t src_vbl, uint32_t packet_continue);
thames_encoded asm_HWALDBC_SE(thames_unit unit, uint32_t packet_continue);

#define HWALDBC_SE_1(unit) (_SLOT_BEGIN(THAMES_INSN_HWALDBC_SE) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(0))
#define HWALDBC_SE_2(unit, packet_continue)                                                                            \
   (_SLOT_BEGIN(THAMES_INSN_HWALDBC_SE) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(packet_continue))
#define HWALDBC_SE(...) _C7X_DISPATCH(HWALDBC_SE, __VA_ARGS__)

#define HWALDBC_3(unit, dst_vbl, src_vbl)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_HWALDBC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (dst_vbl)) _SLOT_P(2, (src_vbl))        \
       _SLOT_PC(0))
#define HWALDBC_4(unit, dst_vbl, src_vbl, packet_continue)                                                             \
   (_SLOT_BEGIN(THAMES_INSN_HWALDBC) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (dst_vbl)) _SLOT_P(2, (src_vbl))        \
       _SLOT_PC(packet_continue))
#define HWALDBC(...) _C7X_DISPATCH(HWALDBC, __VA_ARGS__)

#define HWALDBC_VBL_SE_3(unit, dst_vbl, se_idx)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_HWALDBC_VBL_SE) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (dst_vbl)) _SLOT_P(2, (se_idx))  \
       _SLOT_PC(0))
#define HWALDBC_VBL_SE_4(unit, dst_vbl, se_idx, packet_continue)                                                       \
   (_SLOT_BEGIN(THAMES_INSN_HWALDBC_VBL_SE) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (dst_vbl)) _SLOT_P(2, (se_idx))  \
       _SLOT_PC(packet_continue))
#define HWALDBC_VBL_SE(...) _C7X_DISPATCH(HWALDBC_VBL_SE, __VA_ARGS__)

#define HWALDBC_SE_VBL_3(unit, se_idx, src_vbl)                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_HWALDBC_SE_VBL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (se_idx)) _SLOT_P(2, (src_vbl))  \
       _SLOT_PC(0))
#define HWALDBC_SE_VBL_4(unit, se_idx, src_vbl, packet_continue)                                                       \
   (_SLOT_BEGIN(THAMES_INSN_HWALDBC_SE_VBL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (se_idx)) _SLOT_P(2, (src_vbl))  \
       _SLOT_PC(packet_continue))
#define HWALDBC_SE_VBL(...) _C7X_DISPATCH(HWALDBC_SE_VBL, __VA_ARGS__)
#endif
