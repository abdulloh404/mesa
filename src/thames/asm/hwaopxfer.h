/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_HWAOPXFER_H
#define C7X_HWAOPXFER_H

#include "asm_types.h"
#include "c7x_encoder.h"

/* A-matrix source constants (match __MMA_A_SOURCE_SELECT enum) */
#define C7X_MMA_A_SOURCE_LDA    0u
#define C7X_MMA_A_SOURCE_SA0    4u
#define C7X_MMA_A_SOURCE_SA1    5u
#define C7X_MMA_A_SOURCE_SA2    6u
#define C7X_MMA_A_SOURCE_SA3    7u
#define C7X_MMA_A_SOURCE_SA0ADV 20u
#define C7X_MMA_A_SOURCE_SA1ADV 21u
#define C7X_MMA_A_SOURCE_SA2ADV 22u
#define C7X_MMA_A_SOURCE_SA3ADV 23u

/* PSA mask/advance constants (match __MMA_XFER_MASK enum) */
#define C7X_XFER_MASK_PSA0    4u
#define C7X_XFER_MASK_PSA1    5u
#define C7X_XFER_MASK_PSA2    6u
#define C7X_XFER_MASK_PSA3    7u
#define C7X_XFER_MASK_PSA0ADV 12u
#define C7X_XFER_MASK_PSA1ADV 13u
#define C7X_XFER_MASK_PSA2ADV 14u
#define C7X_XFER_MASK_PSA3ADV 15u

thames_encoded asm_HWAOPXFER(thames_unit unit, uint32_t packet_continue);
/* SA-source form: HWAOPXFER .S1 SAn,MMA_ANY */
thames_encoded asm_HWAOPXFER_A(thames_unit unit, uint32_t a_source, uint32_t packet_continue);
/* Mask form: HWAOPXFERB/H .S1 a_source,PSAx[++] */
thames_encoded asm_HWAOPXFER_MASK(thames_unit unit, uint32_t is_halfword, uint32_t a_source, uint32_t xfer_mask,
                                  uint32_t packet_continue);

#define HWAOPXFER_1(unit) (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(0))
#define HWAOPXFER_2(unit, packet_continue)                                                                             \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_PC(packet_continue))
/* The operand-less HWAOPXFERB/H spellings carry an implied LDA,PSA2++ */
#define HWAOPXFERB_1(unit)                  HWAOPXFERB_3(unit, LDA, PSA2ADV)
#define HWAOPXFERB_2(unit, packet_continue) HWAOPXFERB_4(unit, LDA, PSA2ADV, packet_continue)
/* Mask form: HWAOPXFERB(unit, a_src_token, xfer_mask_token) */
#define HWAOPXFERB_3(unit, a_src, xfer_mask)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER_MASK) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, 0u)                              \
       _SLOT_P(2, C7X_MMA_A_SOURCE_##a_src) _SLOT_P(3, C7X_XFER_MASK_##xfer_mask) _SLOT_PC(0))
#define HWAOPXFERB_4(unit, a_src, xfer_mask, packet_continue)                                                          \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER_MASK) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, 0u)                              \
       _SLOT_P(2, C7X_MMA_A_SOURCE_##a_src) _SLOT_P(3, C7X_XFER_MASK_##xfer_mask) _SLOT_PC(packet_continue))
/* Predicated mask form: the predicate rides the packet CCEXT header; the word
 * is otherwise the plain HWAOPXFERB.  p[0]=unit, p[1]=halfword, p[2]=a_src,
 * p[3]=xfer_mask, p[4:6]=pred. */
#define HWAOPXFERB_P_4(pred, unit, a_src, xfer_mask)                                                                   \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER_MASK_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, 0u)                            \
       _SLOT_P(2, C7X_MMA_A_SOURCE_##a_src) _SLOT_P(3, C7X_XFER_MASK_##xfer_mask) _SLOT_P(4, (pred).bank)              \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(0))
#define HWAOPXFERB_P_5(pred, unit, a_src, xfer_mask, packet_continue)                                                  \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER_MASK_P) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, 0u)                            \
       _SLOT_P(2, C7X_MMA_A_SOURCE_##a_src) _SLOT_P(3, C7X_XFER_MASK_##xfer_mask) _SLOT_P(4, (pred).bank)              \
          _SLOT_P(5, (pred).num) _SLOT_P(6, (pred).neg) _SLOT_PC(packet_continue))
#define HWAOPXFERB_P(...)                   _C7X_DISPATCH(HWAOPXFERB_P, __VA_ARGS__)
#define HWAOPXFERH_1(unit)                  HWAOPXFERH_3(unit, LDA, PSA2ADV)
#define HWAOPXFERH_2(unit, packet_continue) HWAOPXFERH_4(unit, LDA, PSA2ADV, packet_continue)
/* Mask form: HWAOPXFERH(unit, a_src_token, xfer_mask_token) */
#define HWAOPXFERH_3(unit, a_src, xfer_mask)                                                                           \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER_MASK) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, 1u)                              \
       _SLOT_P(2, C7X_MMA_A_SOURCE_##a_src) _SLOT_P(3, C7X_XFER_MASK_##xfer_mask) _SLOT_PC(0))
#define HWAOPXFERH_4(unit, a_src, xfer_mask, packet_continue)                                                          \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER_MASK) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, 1u)                              \
       _SLOT_P(2, C7X_MMA_A_SOURCE_##a_src) _SLOT_P(3, C7X_XFER_MASK_##xfer_mask) _SLOT_PC(packet_continue))
#define HWAOPXFER(...) _C7X_DISPATCH(HWAOPXFER, __VA_ARGS__)
#define HWAOPXFER_A_2(unit, a_src)                                                                                     \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER_A) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_A_SOURCE_##a_src)           \
       _SLOT_PC(0))
#define HWAOPXFER_A_3(unit, a_src, packet_continue)                                                                    \
   (_SLOT_BEGIN(THAMES_INSN_HWAOPXFER_A) _SLOT_P(0, THAMES_UNIT_##unit) _SLOT_P(1, C7X_MMA_A_SOURCE_##a_src)           \
       _SLOT_PC(packet_continue))
#define HWAOPXFER_A(...) _C7X_DISPATCH(HWAOPXFER_A, __VA_ARGS__)
#define HWAOPXFERB(...)  _C7X_DISPATCH(HWAOPXFERB, __VA_ARGS__)
#define HWAOPXFERH(...)  _C7X_DISPATCH(HWAOPXFERH, __VA_ARGS__)
#endif
