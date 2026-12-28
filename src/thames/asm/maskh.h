/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_MASKH_H
#define C7X_MASKH_H

#include "asm_types.h"

/* P-unit PSA form: MASKH .P2 PSAn, Pdst */
thames_encoded asm_MASKH_PSA(uint32_t psa_idx, uint32_t pdst, uint32_t packet_continue);

#define MASKH_PSA_2(psa_idx, pdst)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_MASKH_PSA) _SLOT_P(0, (psa_idx)) _SLOT_P(1, (pdst)) _SLOT_PC(0))
#define MASKH_PSA_3(psa_idx, pdst, packet_continue)                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_MASKH_PSA) _SLOT_P(0, (psa_idx)) _SLOT_P(1, (pdst)) _SLOT_PC(packet_continue))
#define MASKH_PSA(...) _C7X_DISPATCH(MASKH_PSA, __VA_ARGS__)

#endif /* C7X_MASKH_H */
