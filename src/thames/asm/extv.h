/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_EXTV_H
#define C7X_EXTV_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_EXTV(thames_unit unit, uint32_t src_num, uint32_t imm1, uint32_t imm2, uint32_t imm3,
                        uint32_t dst_num, uint32_t packet_continue);

#define EXTV_6(unit, src_num, imm1, imm2, imm3, dst_num)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_EXTV) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (src_num)) _SLOT_P(2, (imm1))              \
       _SLOT_P(3, (imm2)) _SLOT_P(4, (imm3)) _SLOT_P(5, (dst_num)) _SLOT_PC(0))
#define EXTV_7(unit, src_num, imm1, imm2, imm3, dst_num, packet_continue)                                              \
   (_SLOT_BEGIN(THAMES_INSN_EXTV) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (src_num)) _SLOT_P(2, (imm1))              \
       _SLOT_P(3, (imm2)) _SLOT_P(4, (imm3)) _SLOT_P(5, (dst_num)) _SLOT_PC(packet_continue))
#define EXTV(...) _C7X_DISPATCH(EXTV, __VA_ARGS__)

thames_encoded asm_EXTV_VB(thames_unit unit, uint32_t vb_num, uint32_t imm1, uint32_t imm2, uint32_t imm3,
                           uint32_t dst_num, uint32_t dst_bank_code, uint32_t packet_continue);

#define EXTV_VB_7(unit, vb_num, imm1, imm2, imm3, dst_num, dst_bank_code)                                              \
   (_SLOT_BEGIN(THAMES_INSN_EXTV_VB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (vb_num)) _SLOT_P(2, (imm1))            \
       _SLOT_P(3, (imm2)) _SLOT_P(4, (imm3)) _SLOT_P(5, (dst_num)) _SLOT_P(6, (dst_bank_code)) _SLOT_PC(0))
#define EXTV_VB_8(unit, vb_num, imm1, imm2, imm3, dst_num, dst_bank_code, packet_continue)                             \
   (_SLOT_BEGIN(THAMES_INSN_EXTV_VB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (vb_num)) _SLOT_P(2, (imm1)) _SLOT_P(   \
      3, (imm2)) _SLOT_P(4, (imm3)) _SLOT_P(5, (dst_num)) _SLOT_P(6, (dst_bank_code)) _SLOT_PC(packet_continue))
#define EXTV_VB(...) _C7X_DISPATCH(EXTV_VB, __VA_ARGS__)
#endif
