/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VPACKP2_H
#define C7X_VPACKP2_H

#include <stdint.h>
#include "asm_types.h"

/*
 * VPACKP2 .S[12][X] src1, src2, dst
 *
 * cross and s1_form are derived from src1.bank:
 *   BANK_B  → S1X (cross, s1)
 *   BANK_AL → S1  (non-cross, s1)
 *   BANK_A  → S2X (cross, s2)
 *   other   → S2  (non-cross, s2)
 */
thames_encoded asm_VPACKP2(thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

/* Slots: 0=UNIT (unused, kept for symmetry), 1/2=src1 bank/num,
 *        3/4=src2 bank/num, 5/6=dst bank/num, PC */
#define VPACKP2_4(unit, src1, src2, dst)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VPACKP2) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)               \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VPACKP2_5(unit, src1, src2, dst, pc)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VPACKP2) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).bank)               \
       _SLOT_P(2, (THAMES_REG_##src1).num) _SLOT_P(3, (THAMES_REG_##src2).bank) _SLOT_P(4, (THAMES_REG_##src2).num)    \
          _SLOT_P(5, (THAMES_REG_##dst).bank) _SLOT_P(6, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VPACKP2(...) _C7X_DISPATCH(VPACKP2, __VA_ARGS__)

#endif /* C7X_VPACKP2_H */
