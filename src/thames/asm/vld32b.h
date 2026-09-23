/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VLD32B_H
#define C7X_VLD32B_H

#include <stdint.h>
#include "asm_types.h"

thames_encoded asm_VLD32B(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VLD32B_PI(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VLD32B_SA(thames_reg base, uint32_t postinc, thames_reg dst, uint32_t packet_continue);
thames_encoded asm_VLD32B_SA2(thames_reg base, uint32_t postinc, thames_reg dst, uint32_t packet_continue);

/* p[0:1]=base, p[2]=offset, p[3:4]=dst */
#define VLD32B_4(unit, base, offset, dst)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B) _SLOT_P(0, (THAMES_REG_PASTE(base)).bank) _SLOT_P(1, (THAMES_REG_PASTE(base)).num) \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(4, (THAMES_REG_PASTE(dst)).num)           \
          _SLOT_PC(0))
#define VLD32B_5(unit, base, offset, dst, pc)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B) _SLOT_P(0, (THAMES_REG_PASTE(base)).bank) _SLOT_P(1, (THAMES_REG_PASTE(base)).num) \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_PASTE(dst)).bank) _SLOT_P(4, (THAMES_REG_PASTE(dst)).num)           \
          _SLOT_PC(pc))
#define VLD32B(...) _C7X_DISPATCH(VLD32B, __VA_ARGS__)
/* Predicated form: the predicate rides the packet CCEXT header, the word is
 * otherwise the plain VLD32B.  p[0]=unit, p[1:2]=base, p[3]=offset, p[4:5]=dst,
 * p[6:8]=pred. */
#define VLD32B_P_5(pred, unit, base, offset, dst)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)              \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, (offset)) _SLOT_P(4, (THAMES_REG_##dst).bank)                    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(0))
#define VLD32B_P_6(pred, unit, base, offset, dst, packet_continue)                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)              \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, (offset)) _SLOT_P(4, (THAMES_REG_##dst).bank)                    \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).bank) _SLOT_P(7, (pred).num) _SLOT_P(8, (pred).neg)     \
             _SLOT_PC(packet_continue))
#define VLD32B_P(...) _C7X_DISPATCH(VLD32B_P, __VA_ARGS__)
/* SA form: p[0:1]=base, p[2]=postinc, p[3:4]=dst */
#define VLD32B_SA_4(unit, base, sa3, dst)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, 0) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD32B_SA_5(unit, base, sa3, dst, pc)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, 0) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD32B_SA(...) _C7X_DISPATCH(VLD32B_SA, __VA_ARGS__)
#define VLD32B_SA_PI_4(unit, base, sa3, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, 1) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD32B_SA_PI_5(unit, base, sa3, dst, pc)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, 1) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD32B_SA_PI(...) _C7X_DISPATCH(VLD32B_SA_PI, __VA_ARGS__)
/* SA form with predication: p[0]=unit, p[1:2]=base, p[3]=postinc, p[4:5]=dst, p[6:7]=pred */
#define VLD32B_SA_P_6(pred, unit, base, sa3, dst, packet_continue)                                                     \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)           \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, 0) _SLOT_P(4, (THAMES_REG_##dst).bank)                           \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define VLD32B_SA_P_5(pred, unit, base, sa3, dst) VLD32B_SA_P_6(pred, unit, base, sa3, dst, 0)
#define VLD32B_SA_P(...)                          _C7X_DISPATCH(VLD32B_SA_P, __VA_ARGS__)
#define VLD32B_SA_PI_P_6(pred, unit, base, sa3, dst, packet_continue)                                                  \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)           \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, 1) _SLOT_P(4, (THAMES_REG_##dst).bank)                           \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define VLD32B_SA_PI_P_5(pred, unit, base, sa3, dst) VLD32B_SA_PI_P_6(pred, unit, base, sa3, dst, 0)
#define VLD32B_SA_PI_P(...)                          _C7X_DISPATCH(VLD32B_SA_PI_P, __VA_ARGS__)
/* SA2 form with predication: p[0]=unit, p[1:2]=base, p[3]=postinc, p[4:5]=dst,
 * p[6:7]=pred. */
#define VLD32B_SA2_P_6(pred, unit, base, sa2, dst, packet_continue)                                                    \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA2_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)          \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, 0) _SLOT_P(4, (THAMES_REG_##dst).bank)                           \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define VLD32B_SA2_P_5(pred, unit, base, sa2, dst) VLD32B_SA2_P_6(pred, unit, base, sa2, dst, 0)
#define VLD32B_SA2_P(...)                          _C7X_DISPATCH(VLD32B_SA2_P, __VA_ARGS__)
#define VLD32B_SA2_PI_P_6(pred, unit, base, sa2, dst, packet_continue)                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA2_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##base).bank)          \
       _SLOT_P(2, (THAMES_REG_##base).num) _SLOT_P(3, 1) _SLOT_P(4, (THAMES_REG_##dst).bank)                           \
          _SLOT_P(5, (THAMES_REG_##dst).num) _SLOT_P(6, (pred).num) _SLOT_P(7, (pred).neg) _SLOT_PC(packet_continue))
#define VLD32B_SA2_PI_P_5(pred, unit, base, sa2, dst) VLD32B_SA2_PI_P_6(pred, unit, base, sa2, dst, 0)
#define VLD32B_SA2_PI_P(...)                          _C7X_DISPATCH(VLD32B_SA2_PI_P, __VA_ARGS__)
#define VLD32B_PI_4(unit, base, offset, dst)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_PI) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD32B_PI_5(unit, base, offset, dst, pc)                                                                       \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_PI) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)        \
       _SLOT_P(2, (offset)) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD32B_PI(...) _C7X_DISPATCH(VLD32B_PI, __VA_ARGS__)

/* SA1++ form: VLD32B .D1 *An(SA1++),VBLx */
thames_encoded asm_VLD32B_SA1(thames_reg base, thames_reg dst, uint32_t packet_continue);

#define VLD32B_SA1_4(unit, base, sa, dst)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA1) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)       \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD32B_SA1_5(unit, base, sa, dst, pc)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA1) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)       \
       _SLOT_P(2, (THAMES_REG_##dst).bank) _SLOT_P(3, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD32B_SA1(...) _C7X_DISPATCH(VLD32B_SA1, __VA_ARGS__)

/* SA2 form: p[0:1]=base, p[2]=postinc(0 or 1), p[3:4]=dst */
#define VLD32B_SA2_4(unit, base, sa2, dst)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA2) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)       \
       _SLOT_P(2, 0) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD32B_SA2_5(unit, base, sa2, dst, pc)                                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA2) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)       \
       _SLOT_P(2, 0) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD32B_SA2(...) _C7X_DISPATCH(VLD32B_SA2, __VA_ARGS__)
#define VLD32B_SA2_PI_4(unit, base, sa2, dst)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA2) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)       \
       _SLOT_P(2, 1) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(0))
#define VLD32B_SA2_PI_5(unit, base, sa2, dst, pc)                                                                      \
   (_SLOT_BEGIN(THAMES_INSN_VLD32B_SA2) _SLOT_P(0, (THAMES_REG_##base).bank) _SLOT_P(1, (THAMES_REG_##base).num)       \
       _SLOT_P(2, 1) _SLOT_P(3, (THAMES_REG_##dst).bank) _SLOT_P(4, (THAMES_REG_##dst).num) _SLOT_PC(pc))
#define VLD32B_SA2_PI(...) _C7X_DISPATCH(VLD32B_SA2_PI, __VA_ARGS__)
#endif
