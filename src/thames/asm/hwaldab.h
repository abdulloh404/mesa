/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWALDAB_H
#define C7X_HWALDAB_H

#include "asm_types.h"

thames_encoded asm_HWALDAB(thames_unit unit, uint32_t packet_continue);
thames_encoded asm_HWALDAB_SE0PP_VBL(thames_unit unit, uint32_t vbl_num, uint32_t packet_continue);
thames_encoded asm_HWALDAB_SE0PP_VBM(thames_unit unit, uint32_t vbm_num, uint32_t packet_continue);
thames_encoded asm_HWALDAB_SE0PP_VB(thames_unit unit, uint32_t vb_num, uint32_t packet_continue);
thames_encoded asm_HWALDAB_VBL_SE1PP(thames_unit unit, uint32_t vbl_num, uint32_t packet_continue);
thames_encoded asm_HWALDAB_SE0_SE1PP(thames_unit unit, uint32_t packet_continue);

/* SE0++,SE1++ — original form */
#define HWALDAB_1(unit) (_SLOT_BEGIN(THAMES_INSN_HWALDAB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(0))
#define HWALDAB_2(unit, packet_continue)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(packet_continue))
#define HWALDAB(...) _C7X_DISPATCH(HWALDAB, __VA_ARGS__)

/* SE0++,VBLn */
#define HWALDAB_SE0PP_VBL_2(unit, vbl_num)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_SE0PP_VBL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, vbl_num) _SLOT_PC(0))
#define HWALDAB_SE0PP_VBL_3(unit, vbl_num, pc)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_SE0PP_VBL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, vbl_num) _SLOT_PC(pc))
#define HWALDAB_SE0PP_VBL(...) _C7X_DISPATCH(HWALDAB_SE0PP_VBL, __VA_ARGS__)

/* SE0++,VBMn (.N2 only) */
#define HWALDAB_SE0PP_VBM_2(unit, vbm_num)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_SE0PP_VBM) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, vbm_num) _SLOT_PC(0))
#define HWALDAB_SE0PP_VBM_3(unit, vbm_num, pc)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_SE0PP_VBM) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, vbm_num) _SLOT_PC(pc))
#define HWALDAB_SE0PP_VBM(...) _C7X_DISPATCH(HWALDAB_SE0PP_VBM, __VA_ARGS__)

/* SE0++,VBn */
#define HWALDAB_SE0PP_VB_2(unit, vb_num)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_SE0PP_VB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, vb_num) _SLOT_PC(0))
#define HWALDAB_SE0PP_VB_3(unit, vb_num, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_SE0PP_VB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, vb_num) _SLOT_PC(pc))
#define HWALDAB_SE0PP_VB(...) _C7X_DISPATCH(HWALDAB_SE0PP_VB, __VA_ARGS__)

/* VBLn,SE1++ */
#define HWALDAB_VBL_SE1PP_2(unit, vbl_num)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_VBL_SE1PP) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, vbl_num) _SLOT_PC(0))
#define HWALDAB_VBL_SE1PP_3(unit, vbl_num, pc)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_VBL_SE1PP) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, vbl_num) _SLOT_PC(pc))
#define HWALDAB_VBL_SE1PP(...) _C7X_DISPATCH(HWALDAB_VBL_SE1PP, __VA_ARGS__)

/* SE0,SE1++ */
#define HWALDAB_SE0_SE1PP_1(unit)                                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_SE0_SE1PP) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(0))
#define HWALDAB_SE0_SE1PP_2(unit, pc)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_HWALDAB_SE0_SE1PP) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(pc))
#define HWALDAB_SE0_SE1PP(...) _C7X_DISPATCH(HWALDAB_SE0_SE1PP, __VA_ARGS__)

#endif
