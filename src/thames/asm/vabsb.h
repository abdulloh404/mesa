/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VABSB_H
#define C7X_VABSB_H

#include "asm_types.h"

thames_encoded asm_VABSB(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue);

#define VABSB_3(unit, src, dst)                                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_VABSB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(         \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VABSB_4(unit, src, dst, packet_continue)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VABSB) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_PC(packet_continue))
#define VABSB(...) _C7X_DISPATCH(VABSB, __VA_ARGS__)

#define VABSB_P_4(pred, unit, src, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VABSB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(0))
#define VABSB_P_5(pred, unit, src, dst, packet_continue)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VABSB_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(packet_continue))
#define VABSB_P(...) _C7X_DISPATCH(VABSB_P, __VA_ARGS__)

thames_encoded asm_VABSH(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue);

#define VABSH_3(unit, src, dst)                                                                                        \
   (_SLOT_BEGIN(THAMES_INSN_VABSH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank) _SLOT_P(         \
      2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VABSH_4(unit, src, dst, packet_continue)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VABSH) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                  \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_PC(packet_continue))
#define VABSH(...) _C7X_DISPATCH(VABSH, __VA_ARGS__)

#define VABSH_P_4(pred, unit, src, dst)                                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VABSH_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(0))
#define VABSH_P_5(pred, unit, src, dst, packet_continue)                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VABSH_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src).bank)                \
       _SLOT_P(2, (THAMES_REG_##src).num) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num)       \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(packet_continue))
#define VABSH_P(...) _C7X_DISPATCH(VABSH_P, __VA_ARGS__)
#endif
