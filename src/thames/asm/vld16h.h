/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLD16H_H
#define C7X_VLD16H_H

#include <stdint.h>
#include "asm_types.h"

/* Post-increment SA1 form: VLD16H .D1 *An(SA1++),VBLx */
thames_encoded asm_VLD16H(thames_reg base, thames_reg dst, uint32_t packet_continue);

#define VLD16H_4(unit, base, sa, dst)                                                                                  \
   (_SLOT_BEGIN(THAMES_INSN_VLD16H) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)           \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD16H_5(unit, base, sa, dst, pc)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VLD16H) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)           \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD16H(...) _C7X_DISPATCH(VLD16H, __VA_ARGS__)

/* SA2++ form: VLD16H .D1 *Rn(SA2++),VBLx
 * Encoding: VLD32B_SA2++ with bit5 set (+0x20). */
thames_encoded asm_VLD16H_SA2_PI(thames_reg base, thames_reg dst, uint32_t packet_continue);

#define VLD16H_SA2_PI_4(unit, base, sa, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VLD16H_SA2PI) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)     \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD16H_SA2_PI_5(unit, base, sa, dst, pc)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VLD16H_SA2PI) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)     \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD16H_SA2_PI(...) _C7X_DISPATCH(VLD16H_SA2_PI, __VA_ARGS__)

#endif
