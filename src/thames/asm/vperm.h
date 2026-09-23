/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VPERM_H
#define C7X_VPERM_H

#include "asm_types.h"
#include "c7x_encoder.h"

/*
 * VPERM encoders.
 *
 * Two distinct instruction forms, both restricted to unit C2:
 *
 * VPERM  src1, src2, dst   (3-operand; dst[i] = src2[src1[i]])
 *
 * VPERMHH/VPERMLL/VPERMEEB/VPERMOOB/VPERMEEH/VPERMOOH
 *        CUCR0, VBMx, VBMy, VBz   (4-operand; dst is VBz)
 *   b31:27 = vbz_num >> 1
 *   b26    = vbz_num & 1
 *   b25:22 = 0b1000 (8)
 *   b21:18 = (vbmy_num << 2) | 2  (vbmy in bits[21:20]; bits[19:18] = 0b10)
 *   b15:14 = vbmx_num           (first VBM operand)
 *   b13:8  = opcode byte (see below)
 *   b7:0   = 0x0e
 *
 * Opcode bytes for 4-operand variants:
 *   VPERMHH  = 0x3c
 *   VPERMLL  = 0x3d
 *   VPERMOOH = 0x2e
 *   VPERMOOB = 0x2d
 *   VPERMEEH = 0x2f
 *   VPERMEEB = 0x2c
 */

/* opcodes for the 4-operand VPERM variants (b13:8 field) */
#define C7X_VPERM4_OP_VPERMHH  0x3cu
#define C7X_VPERM4_OP_VPERMLL  0x3du
#define C7X_VPERM4_OP_VPERMOOH 0x2eu
#define C7X_VPERM4_OP_VPERMOOB 0x2du
#define C7X_VPERM4_OP_VPERMEEH 0x2fu
#define C7X_VPERM4_OP_VPERMEEB 0x2cu

/* asm_VPERM: unit, src1 (the control), src2, dst -> packet_continue */
thames_encoded asm_VPERM(thames_unit unit, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue);

/* asm_VPERM4: unit, vbmx_num, vbmy_num, vbz_num, opcode, src2_is_vbm -> pc */
thames_encoded asm_VPERM4(thames_unit unit, uint32_t vbmx_num, uint32_t vbmy_num, uint32_t vbz_num, uint32_t opcode,
                          uint32_t src2_is_vbm, uint32_t packet_continue);

/* asm_VHPACKL: .C2 VBMx,VBMy,VBLdst — same bit layout as VPERM4 but different constants */
thames_encoded asm_VHPACKL(thames_unit unit, uint32_t vbmx_num, uint32_t vbmy_num, uint32_t vbl_flat,
                           uint32_t packet_continue);

/* VPERM(unit, control, src, dst): dst[i] = src[control[i]].  Unit .C2; an
 * operand may be VB, VBM or SE0/SE1/SE0PP/SE1PP. */
#define VPERM_4(unit, src1, src2, dst)                                                                                 \
   (_SLOT_BEGIN(THAMES_INSN_VPERM) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(0))
#define VPERM_5(unit, src1, src2, dst, packet_continue)                                                                \
   (_SLOT_BEGIN(THAMES_INSN_VPERM) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_PASTE(src1)).bank)            \
       _SLOT_P(2, (THAMES_REG_PASTE(src1)).num) _SLOT_P(3, (THAMES_REG_PASTE(src2)).bank)                              \
          _SLOT_P(4, (THAMES_REG_PASTE(src2)).num) _SLOT_P(5, (THAMES_REG_PASTE(dst)).bank)                            \
             _SLOT_P(6, (THAMES_REG_PASTE(dst)).num) _SLOT_PC(packet_continue))
#define VPERM(...) _C7X_DISPATCH(VPERM, __VA_ARGS__)

/* 4-operand VPERM variants: CUCR0 is implicit; operands are VBMx, VBMy, VBz */
#define VPERMHH_4(unit, vbmx, vbmy, vbz)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, (THAMES_REG_VB##vbz).num) _SLOT_P(4, C7X_VPERM4_OP_VPERMHH)   \
          _SLOT_P(5, 1u) _SLOT_PC(0))
#define VPERMHH_5(unit, vbmx, vbmy, vbz, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, (THAMES_REG_VB##vbz).num) _SLOT_P(4, C7X_VPERM4_OP_VPERMHH)   \
          _SLOT_P(5, 1u) _SLOT_PC(packet_continue))
#define VPERMHH(...) _C7X_DISPATCH(VPERMHH, __VA_ARGS__)

#define VPERMLL_4(unit, vbmx, vbmy, vbz)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, (THAMES_REG_VB##vbz).num) _SLOT_P(4, C7X_VPERM4_OP_VPERMLL)   \
          _SLOT_P(5, 1u) _SLOT_PC(0))
#define VPERMLL_5(unit, vbmx, vbmy, vbz, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, (THAMES_REG_VB##vbz).num) _SLOT_P(4, C7X_VPERM4_OP_VPERMLL)   \
          _SLOT_P(5, 1u) _SLOT_PC(packet_continue))
#define VPERMLL(...) _C7X_DISPATCH(VPERMLL, __VA_ARGS__)

/* The VPERM4 destination is a full vector-register token; its six-bit field is
 * the vint flat: VB n -> n, VBM n -> 0x20 + n, VBL n -> 0x30 + n.  The two
 * sources are VBM indices (src1 two bits, src2 four bits with the VBM sub-file
 * bits fixed). */
#define _VPERM4_DST_FLAT(dst)                                                                                          \
   ((THAMES_REG_##dst).bank == BANK_VB                                                                                 \
       ? (THAMES_REG_##dst).num                                                                                        \
       : ((THAMES_REG_##dst).bank == BANK_VBM ? 0x20u + (THAMES_REG_##dst).num : 0x30u + (THAMES_REG_##dst).num))

#define _VPERM4_SRC2_IS_VBM(src2) ((THAMES_REG_##src2).bank == BANK_VBM)

#define VPERMEEB_4(unit, src1, src2, dst)                                                                              \
   ((THAMES_REG_##src1).bank == BANK_VBM ? (void)0 : (void)THAMES_ENCODING_FAIL_WORD(),                                \
    _SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).num)                 \
       _SLOT_P(2, (THAMES_REG_##src2).num) _SLOT_P(3, _VPERM4_DST_FLAT(dst)) _SLOT_P(4, C7X_VPERM4_OP_VPERMEEB)        \
          _SLOT_P(5, _VPERM4_SRC2_IS_VBM(src2)) _SLOT_PC(0))
#define VPERMEEB_5(unit, src1, src2, dst, packet_continue)                                                             \
   ((THAMES_REG_##src1).bank == BANK_VBM ? (void)0 : (void)THAMES_ENCODING_FAIL_WORD(),                                \
    _SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).num)                 \
       _SLOT_P(2, (THAMES_REG_##src2).num) _SLOT_P(3, _VPERM4_DST_FLAT(dst)) _SLOT_P(4, C7X_VPERM4_OP_VPERMEEB)        \
          _SLOT_P(5, _VPERM4_SRC2_IS_VBM(src2)) _SLOT_PC(packet_continue))
#define VPERMEEB(...) _C7X_DISPATCH(VPERMEEB, __VA_ARGS__)

#define VPERMOOB_4(unit, src1, src2, dst)                                                                              \
   ((THAMES_REG_##src1).bank == BANK_VBM ? (void)0 : (void)THAMES_ENCODING_FAIL_WORD(),                                \
    _SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).num)                 \
       _SLOT_P(2, (THAMES_REG_##src2).num) _SLOT_P(3, _VPERM4_DST_FLAT(dst)) _SLOT_P(4, C7X_VPERM4_OP_VPERMOOB)        \
          _SLOT_P(5, _VPERM4_SRC2_IS_VBM(src2)) _SLOT_PC(0))
#define VPERMOOB_5(unit, src1, src2, dst, packet_continue)                                                             \
   ((THAMES_REG_##src1).bank == BANK_VBM ? (void)0 : (void)THAMES_ENCODING_FAIL_WORD(),                                \
    _SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_##src1).num)                 \
       _SLOT_P(2, (THAMES_REG_##src2).num) _SLOT_P(3, _VPERM4_DST_FLAT(dst)) _SLOT_P(4, C7X_VPERM4_OP_VPERMOOB)        \
          _SLOT_P(5, _VPERM4_SRC2_IS_VBM(src2)) _SLOT_PC(packet_continue))
#define VPERMOOB(...) _C7X_DISPATCH(VPERMOOB, __VA_ARGS__)

#define VPERMEEH_4(unit, vbmx, vbmy, vbz)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, (THAMES_REG_VB##vbz).num) _SLOT_P(4, C7X_VPERM4_OP_VPERMEEH)  \
          _SLOT_P(5, 1u) _SLOT_PC(0))
#define VPERMEEH_5(unit, vbmx, vbmy, vbz, packet_continue)                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, (THAMES_REG_VB##vbz).num) _SLOT_P(4, C7X_VPERM4_OP_VPERMEEH)  \
          _SLOT_P(5, 1u) _SLOT_PC(packet_continue))
#define VPERMEEH(...) _C7X_DISPATCH(VPERMEEH, __VA_ARGS__)

#define VPERMOOH_4(unit, vbmx, vbmy, vbz)                                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, (THAMES_REG_VB##vbz).num) _SLOT_P(4, C7X_VPERM4_OP_VPERMOOH)  \
          _SLOT_P(5, 1u) _SLOT_PC(0))
#define VPERMOOH_5(unit, vbmx, vbmy, vbz, packet_continue)                                                             \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, (THAMES_REG_VB##vbz).num) _SLOT_P(4, C7X_VPERM4_OP_VPERMOOH)  \
          _SLOT_P(5, 1u) _SLOT_PC(packet_continue))
#define VPERMOOH(...) _C7X_DISPATCH(VPERMOOH, __VA_ARGS__)

/* VPERMEEB_VBL: VBL destination form (vbl_flat = 0x30 + vbl_num) */
#define VPERMEEB_VBL_4(unit, vbmx, vbmy, vbl)                                                                          \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, 0x30u + (THAMES_REG_VBL##vbl).num)                            \
          _SLOT_P(4, C7X_VPERM4_OP_VPERMEEB) _SLOT_P(5, 1u) _SLOT_PC(0))
#define VPERMEEB_VBL_5(unit, vbmx, vbmy, vbl, packet_continue)                                                         \
   (_SLOT_BEGIN(THAMES_INSN_VPERM4) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)              \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, 0x30u + (THAMES_REG_VBL##vbl).num)                            \
          _SLOT_P(4, C7X_VPERM4_OP_VPERMEEB) _SLOT_P(5, 1u) _SLOT_PC(packet_continue))
#define VPERMEEB_VBL(...) _C7X_DISPATCH(VPERMEEB_VBL, __VA_ARGS__)

/* VHPACKL: .C2 VBMx,VBMy,VBLdst — same layout as VPERM4 but opcode=0x28, base=0x6e */
#define VHPACKL_4(unit, vbmx, vbmy, vbl)                                                                               \
   (_SLOT_BEGIN(THAMES_INSN_VHPACKL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)             \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, 0x30u + (THAMES_REG_VBL##vbl).num) _SLOT_PC(0))
#define VHPACKL_5(unit, vbmx, vbmy, vbl, packet_continue)                                                              \
   (_SLOT_BEGIN(THAMES_INSN_VHPACKL) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, (THAMES_REG_VBM##vbmx).num)             \
       _SLOT_P(2, (THAMES_REG_VBM##vbmy).num) _SLOT_P(3, 0x30u + (THAMES_REG_VBL##vbl).num) _SLOT_PC(packet_continue))
#define VHPACKL(...) _C7X_DISPATCH(VHPACKL, __VA_ARGS__)

#endif /* C7X_VPERM_H */
