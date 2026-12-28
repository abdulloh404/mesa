/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_MASKB_H
#define C7X_MASKB_H

#include "asm_types.h"

/* S-unit form: MASKB .S2[X] src_reg, Pdst */
thames_encoded asm_MASKB_S(thames_unit unit, thames_reg src, uint32_t pdst, uint32_t packet_continue);

/* P-unit form: MASKB .P2 imm6, Pdst */
thames_encoded asm_MASKB_P(uint32_t imm6, uint32_t pdst, uint32_t packet_continue);

/* S-unit: MASKB(S2, src, P0)  or MASKB(S2X, src, P1) */
#define MASKB_S_3(unit, src, pdst)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_MASKB_S) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (pdst)) _SLOT_PC(0))
#define MASKB_S_4(unit, src, pdst, packet_continue)                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_MASKB_S) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src)).bank)           \
       _SLOT_P(2, (THAMES_REG_PASTE(src)).num) _SLOT_P(3, (pdst)) _SLOT_PC(packet_continue))
#define MASKB_S(...) _C7X_DISPATCH(MASKB_S, __VA_ARGS__)

/* P-unit: MASKB_IMM(imm6, P0) */
#define MASKB_IMM_2(imm6, pdst) (_SLOT_BEGIN(THAMES_INSN_MASKB_IMM) _SLOT_P(0, (imm6)) _SLOT_P(1, (pdst)) _SLOT_PC(0))
#define MASKB_IMM_3(imm6, pdst, packet_continue)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_MASKB_IMM) _SLOT_P(0, (imm6)) _SLOT_P(1, (pdst)) _SLOT_PC(packet_continue))
#define MASKB_IMM(...) _C7X_DISPATCH(MASKB_IMM, __VA_ARGS__)

/* P-unit PSA form: MASKB .P2 with PSA source.
 * Always uses .P2 — no unit arg needed (unlike S-unit MASKB_S). */
thames_encoded asm_MASKB_PSA(uint32_t psa_idx, uint32_t pdst, uint32_t packet_continue);
#define MASKB_PSA_2(psa_idx, pdst)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_MASKB_PSA) _SLOT_P(0, (psa_idx)) _SLOT_P(1, (pdst)) _SLOT_PC(0))
#define MASKB_PSA_3(psa_idx, pdst, packet_continue)                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_MASKB_PSA) _SLOT_P(0, (psa_idx)) _SLOT_P(1, (pdst)) _SLOT_PC(packet_continue))
#define MASKB_PSA(...) _C7X_DISPATCH(MASKB_PSA, __VA_ARGS__)
#endif
