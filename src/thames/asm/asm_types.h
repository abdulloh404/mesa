/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_ASM_TYPES_H
#define C7X_ASM_TYPES_H

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "thames_kernel_buffer.h"

/* Abort unconditionally, including in release builds (mesa builds with
 * b_ndebug=if-release, which would otherwise turn this into a silent
 * instruction word of 0 — a mis-encode that only shows up as a hang on
 * real hardware).  Used as a single-expression drop-in for invalid
 * encoding paths:
 *   return THAMES_ENCODING_FAIL();
 */
#define THAMES_ENCODING_FAIL()                                                                                         \
   (fprintf(stderr, "thames: unsupported instruction encoding at %s:%d\n", __FILE__, __LINE__), abort(),               \
    (thames_encoded){0u, 0u, 0u, 0u})

/* The same, for the internal helpers that return a bare instruction word
 * rather than a thames_encoded. */
#define THAMES_ENCODING_FAIL_WORD()                                                                                    \
   (fprintf(stderr, "thames: unsupported instruction encoding at %s:%d\n", __FILE__, __LINE__), abort(), 0u)

/* Variadic dispatch: FOO(...) → FOO_N(...) based on argument count */
#define _C7X_VA_NARGS_(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10, N, ...) N
#define _C7X_VA_NARGS(...)                                              _C7X_VA_NARGS_(__VA_ARGS__, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1)
#define _C7X_PASTE(a, b)                                                a##b
#define _C7X_PASTE2(a, b)                                               _C7X_PASTE(a, b)
#define _C7X_DISPATCH(prefix, ...)                                      _C7X_PASTE2(prefix##_, _C7X_VA_NARGS(__VA_ARGS__))(__VA_ARGS__)

typedef struct {
   uint32_t bank;
   uint32_t num;
} thames_reg;

/* Generic immediate-or-register tagged operand */
typedef struct {
   uint32_t is_imm;
   int64_t imm;
   thames_reg reg;
} thames_src;

static inline thames_src
THAMES_SRC_REG(thames_reg reg)
{
   return (thames_src){0u, 0, reg};
}

static inline thames_src
THAMES_SRC_IMM(int64_t imm)
{
   return (thames_src){1u, imm, (thames_reg){0u, 0u}};
}

typedef struct {
   uint32_t bank;
   uint32_t num;
   uint32_t neg;
} thames_pred;

/* Compute CCEXT predication nibble from a thames_pred.
 * Returns 0 for a null pred (bank == UINT32_MAX), else 2*(num+1)+neg. */
static inline uint8_t
thames_ccext_nibble(thames_pred pr)
{
   if (pr.bank == (uint32_t)-1)
      return 0;
   return (uint8_t)(2u * (pr.num + 1u) + (pr.neg & 1u));
}

/* THAMES_REG_PASTE expands its argument before pasting, so a role macro
 * (itself a further #define) resolves to a register token before
 * THAMES_REG_ is glued onto it. THAMES_REG_##x pastes the literal argument
 * text instead. */
#define THAMES_REG_PASTE(x)  THAMES_REG_PASTE2(x)
#define THAMES_REG_PASTE2(x) THAMES_REG_##x

#define PRED(reg) ((thames_pred){(THAMES_REG_PASTE(reg)).bank, (THAMES_REG_PASTE(reg)).num, 0u})

#define PRED_NOT(reg) ((thames_pred){(THAMES_REG_PASTE(reg)).bank, (THAMES_REG_PASTE(reg)).num, 1u})

enum thames_bank {
   BANK_A = 0,
   BANK_AL = 1,
   BANK_AM = 2,
   BANK_B = 3,
   BANK_BL = 4,
   BANK_BM = 5,
   BANK_D = 6,
   BANK_VB = 7,
   BANK_VBL = 8,
   BANK_VBM = 9,
   BANK_CUCR = 10,
   BANK_PC = 11,
   BANK_RP = 12,
   BANK_ECR = 13,
   BANK_PRED = 14,
   BANK_SA = 15,
   BANK_SE = 16,
   BANK_TSC = 17,
};

enum thames_unit {
   THAMES_UNIT_L1,
   THAMES_UNIT_L1X,
   THAMES_UNIT_L2,
   THAMES_UNIT_L2X,
   THAMES_UNIT_S1,
   THAMES_UNIT_S1X,
   THAMES_UNIT_S2,
   THAMES_UNIT_S2X,
   THAMES_UNIT_M1,
   THAMES_UNIT_M1X,
   THAMES_UNIT_M2,
   THAMES_UNIT_M2X,
   THAMES_UNIT_D1,
   THAMES_UNIT_D1X,
   THAMES_UNIT_D2,
   THAMES_UNIT_D2X,
   THAMES_UNIT_B1,
   THAMES_UNIT_C2,
   THAMES_UNIT_C2X,
   THAMES_UNIT_N1,
   THAMES_UNIT_N1X,
   THAMES_UNIT_N2,
   THAMES_UNIT_N2X,
   THAMES_UNIT_P2,
};

typedef enum thames_unit thames_unit;

#define THAMES_REG_A0  ((thames_reg){BANK_A, 0u})
#define THAMES_REG_A1  ((thames_reg){BANK_A, 1u})
#define THAMES_REG_A2  ((thames_reg){BANK_A, 2u})
#define THAMES_REG_A3  ((thames_reg){BANK_A, 3u})
#define THAMES_REG_A4  ((thames_reg){BANK_A, 4u})
#define THAMES_REG_A5  ((thames_reg){BANK_A, 5u})
#define THAMES_REG_A6  ((thames_reg){BANK_A, 6u})
#define THAMES_REG_A7  ((thames_reg){BANK_A, 7u})
#define THAMES_REG_A8  ((thames_reg){BANK_A, 8u})
#define THAMES_REG_A9  ((thames_reg){BANK_A, 9u})
#define THAMES_REG_A10 ((thames_reg){BANK_A, 10u})
#define THAMES_REG_A11 ((thames_reg){BANK_A, 11u})
#define THAMES_REG_A12 ((thames_reg){BANK_A, 12u})
#define THAMES_REG_A13 ((thames_reg){BANK_A, 13u})
#define THAMES_REG_A14 ((thames_reg){BANK_A, 14u})
#define THAMES_REG_A15 ((thames_reg){BANK_A, 15u})
#define THAMES_REG_A16 ((thames_reg){BANK_A, 16u})
#define THAMES_REG_A17 ((thames_reg){BANK_A, 17u})
#define THAMES_REG_A18 ((thames_reg){BANK_A, 18u})
#define THAMES_REG_A19 ((thames_reg){BANK_A, 19u})
#define THAMES_REG_A20 ((thames_reg){BANK_A, 20u})
#define THAMES_REG_A21 ((thames_reg){BANK_A, 21u})
#define THAMES_REG_A22 ((thames_reg){BANK_A, 22u})
#define THAMES_REG_A23 ((thames_reg){BANK_A, 23u})
#define THAMES_REG_A24 ((thames_reg){BANK_A, 24u})
#define THAMES_REG_A25 ((thames_reg){BANK_A, 25u})
#define THAMES_REG_A26 ((thames_reg){BANK_A, 26u})
#define THAMES_REG_A27 ((thames_reg){BANK_A, 27u})
#define THAMES_REG_A28 ((thames_reg){BANK_A, 28u})
#define THAMES_REG_A29 ((thames_reg){BANK_A, 29u})
#define THAMES_REG_A30 ((thames_reg){BANK_A, 30u})
#define THAMES_REG_A31 ((thames_reg){BANK_A, 31u})

#define THAMES_REG_AL0  ((thames_reg){BANK_AL, 0u})
#define THAMES_REG_AL1  ((thames_reg){BANK_AL, 1u})
#define THAMES_REG_AL2  ((thames_reg){BANK_AL, 2u})
#define THAMES_REG_AL3  ((thames_reg){BANK_AL, 3u})
#define THAMES_REG_AL4  ((thames_reg){BANK_AL, 4u})
#define THAMES_REG_AL5  ((thames_reg){BANK_AL, 5u})
#define THAMES_REG_AL6  ((thames_reg){BANK_AL, 6u})
#define THAMES_REG_AL7  ((thames_reg){BANK_AL, 7u})
#define THAMES_REG_AL8  ((thames_reg){BANK_AL, 8u})
#define THAMES_REG_AL9  ((thames_reg){BANK_AL, 9u})
#define THAMES_REG_AL10 ((thames_reg){BANK_AL, 10u})
#define THAMES_REG_AL11 ((thames_reg){BANK_AL, 11u})
#define THAMES_REG_AL12 ((thames_reg){BANK_AL, 12u})
#define THAMES_REG_AL13 ((thames_reg){BANK_AL, 13u})
#define THAMES_REG_AL14 ((thames_reg){BANK_AL, 14u})
#define THAMES_REG_AL15 ((thames_reg){BANK_AL, 15u})
#define THAMES_REG_AL16 ((thames_reg){BANK_AL, 16u})
#define THAMES_REG_AL17 ((thames_reg){BANK_AL, 17u})
#define THAMES_REG_AL18 ((thames_reg){BANK_AL, 18u})
#define THAMES_REG_AL19 ((thames_reg){BANK_AL, 19u})
#define THAMES_REG_AL20 ((thames_reg){BANK_AL, 20u})
#define THAMES_REG_AL21 ((thames_reg){BANK_AL, 21u})
#define THAMES_REG_AL22 ((thames_reg){BANK_AL, 22u})
#define THAMES_REG_AL23 ((thames_reg){BANK_AL, 23u})
#define THAMES_REG_AL24 ((thames_reg){BANK_AL, 24u})
#define THAMES_REG_AL25 ((thames_reg){BANK_AL, 25u})
#define THAMES_REG_AL26 ((thames_reg){BANK_AL, 26u})
#define THAMES_REG_AL27 ((thames_reg){BANK_AL, 27u})
#define THAMES_REG_AL28 ((thames_reg){BANK_AL, 28u})
#define THAMES_REG_AL29 ((thames_reg){BANK_AL, 29u})
#define THAMES_REG_AL30 ((thames_reg){BANK_AL, 30u})
#define THAMES_REG_AL31 ((thames_reg){BANK_AL, 31u})

#define THAMES_REG_AM0  ((thames_reg){BANK_AM, 0u})
#define THAMES_REG_AM1  ((thames_reg){BANK_AM, 1u})
#define THAMES_REG_AM2  ((thames_reg){BANK_AM, 2u})
#define THAMES_REG_AM3  ((thames_reg){BANK_AM, 3u})
#define THAMES_REG_AM4  ((thames_reg){BANK_AM, 4u})
#define THAMES_REG_AM5  ((thames_reg){BANK_AM, 5u})
#define THAMES_REG_AM6  ((thames_reg){BANK_AM, 6u})
#define THAMES_REG_AM7  ((thames_reg){BANK_AM, 7u})
#define THAMES_REG_AM8  ((thames_reg){BANK_AM, 8u})
#define THAMES_REG_AM9  ((thames_reg){BANK_AM, 9u})
#define THAMES_REG_AM10 ((thames_reg){BANK_AM, 10u})
#define THAMES_REG_AM11 ((thames_reg){BANK_AM, 11u})
#define THAMES_REG_AM12 ((thames_reg){BANK_AM, 12u})
#define THAMES_REG_AM13 ((thames_reg){BANK_AM, 13u})
#define THAMES_REG_AM14 ((thames_reg){BANK_AM, 14u})
#define THAMES_REG_AM15 ((thames_reg){BANK_AM, 15u})
#define THAMES_REG_AM16 ((thames_reg){BANK_AM, 16u})
#define THAMES_REG_AM17 ((thames_reg){BANK_AM, 17u})
#define THAMES_REG_AM18 ((thames_reg){BANK_AM, 18u})
#define THAMES_REG_AM19 ((thames_reg){BANK_AM, 19u})
#define THAMES_REG_AM20 ((thames_reg){BANK_AM, 20u})
#define THAMES_REG_AM21 ((thames_reg){BANK_AM, 21u})
#define THAMES_REG_AM22 ((thames_reg){BANK_AM, 22u})
#define THAMES_REG_AM23 ((thames_reg){BANK_AM, 23u})
#define THAMES_REG_AM24 ((thames_reg){BANK_AM, 24u})
#define THAMES_REG_AM25 ((thames_reg){BANK_AM, 25u})
#define THAMES_REG_AM26 ((thames_reg){BANK_AM, 26u})
#define THAMES_REG_AM27 ((thames_reg){BANK_AM, 27u})
#define THAMES_REG_AM28 ((thames_reg){BANK_AM, 28u})
#define THAMES_REG_AM29 ((thames_reg){BANK_AM, 29u})
#define THAMES_REG_AM30 ((thames_reg){BANK_AM, 30u})
#define THAMES_REG_AM31 ((thames_reg){BANK_AM, 31u})

#define THAMES_REG_B0  ((thames_reg){BANK_B, 0u})
#define THAMES_REG_B1  ((thames_reg){BANK_B, 1u})
#define THAMES_REG_B2  ((thames_reg){BANK_B, 2u})
#define THAMES_REG_B3  ((thames_reg){BANK_B, 3u})
#define THAMES_REG_B4  ((thames_reg){BANK_B, 4u})
#define THAMES_REG_B5  ((thames_reg){BANK_B, 5u})
#define THAMES_REG_B6  ((thames_reg){BANK_B, 6u})
#define THAMES_REG_B7  ((thames_reg){BANK_B, 7u})
#define THAMES_REG_B8  ((thames_reg){BANK_B, 8u})
#define THAMES_REG_B9  ((thames_reg){BANK_B, 9u})
#define THAMES_REG_B10 ((thames_reg){BANK_B, 10u})
#define THAMES_REG_B11 ((thames_reg){BANK_B, 11u})
#define THAMES_REG_B12 ((thames_reg){BANK_B, 12u})
#define THAMES_REG_B13 ((thames_reg){BANK_B, 13u})
#define THAMES_REG_B14 ((thames_reg){BANK_B, 14u})
#define THAMES_REG_B15 ((thames_reg){BANK_B, 15u})
#define THAMES_REG_B16 ((thames_reg){BANK_B, 16u})
#define THAMES_REG_B17 ((thames_reg){BANK_B, 17u})
#define THAMES_REG_B18 ((thames_reg){BANK_B, 18u})
#define THAMES_REG_B19 ((thames_reg){BANK_B, 19u})
#define THAMES_REG_B20 ((thames_reg){BANK_B, 20u})
#define THAMES_REG_B21 ((thames_reg){BANK_B, 21u})
#define THAMES_REG_B22 ((thames_reg){BANK_B, 22u})
#define THAMES_REG_B23 ((thames_reg){BANK_B, 23u})
#define THAMES_REG_B24 ((thames_reg){BANK_B, 24u})
#define THAMES_REG_B25 ((thames_reg){BANK_B, 25u})
#define THAMES_REG_B26 ((thames_reg){BANK_B, 26u})
#define THAMES_REG_B27 ((thames_reg){BANK_B, 27u})
#define THAMES_REG_B28 ((thames_reg){BANK_B, 28u})
#define THAMES_REG_B29 ((thames_reg){BANK_B, 29u})
#define THAMES_REG_B30 ((thames_reg){BANK_B, 30u})
#define THAMES_REG_B31 ((thames_reg){BANK_B, 31u})

#define THAMES_REG_BL0  ((thames_reg){BANK_BL, 0u})
#define THAMES_REG_BL1  ((thames_reg){BANK_BL, 1u})
#define THAMES_REG_BL2  ((thames_reg){BANK_BL, 2u})
#define THAMES_REG_BL3  ((thames_reg){BANK_BL, 3u})
#define THAMES_REG_BL4  ((thames_reg){BANK_BL, 4u})
#define THAMES_REG_BL5  ((thames_reg){BANK_BL, 5u})
#define THAMES_REG_BL6  ((thames_reg){BANK_BL, 6u})
#define THAMES_REG_BL7  ((thames_reg){BANK_BL, 7u})
#define THAMES_REG_BL8  ((thames_reg){BANK_BL, 8u})
#define THAMES_REG_BL9  ((thames_reg){BANK_BL, 9u})
#define THAMES_REG_BL10 ((thames_reg){BANK_BL, 10u})
#define THAMES_REG_BL11 ((thames_reg){BANK_BL, 11u})
#define THAMES_REG_BL12 ((thames_reg){BANK_BL, 12u})
#define THAMES_REG_BL13 ((thames_reg){BANK_BL, 13u})
#define THAMES_REG_BL14 ((thames_reg){BANK_BL, 14u})
#define THAMES_REG_BL15 ((thames_reg){BANK_BL, 15u})
#define THAMES_REG_BL16 ((thames_reg){BANK_BL, 16u})
#define THAMES_REG_BL17 ((thames_reg){BANK_BL, 17u})
#define THAMES_REG_BL18 ((thames_reg){BANK_BL, 18u})
#define THAMES_REG_BL19 ((thames_reg){BANK_BL, 19u})
#define THAMES_REG_BL20 ((thames_reg){BANK_BL, 20u})
#define THAMES_REG_BL21 ((thames_reg){BANK_BL, 21u})
#define THAMES_REG_BL22 ((thames_reg){BANK_BL, 22u})
#define THAMES_REG_BL23 ((thames_reg){BANK_BL, 23u})
#define THAMES_REG_BL24 ((thames_reg){BANK_BL, 24u})
#define THAMES_REG_BL25 ((thames_reg){BANK_BL, 25u})
#define THAMES_REG_BL26 ((thames_reg){BANK_BL, 26u})
#define THAMES_REG_BL27 ((thames_reg){BANK_BL, 27u})
#define THAMES_REG_BL28 ((thames_reg){BANK_BL, 28u})
#define THAMES_REG_BL29 ((thames_reg){BANK_BL, 29u})
#define THAMES_REG_BL30 ((thames_reg){BANK_BL, 30u})
#define THAMES_REG_BL31 ((thames_reg){BANK_BL, 31u})

#define THAMES_REG_BM0  ((thames_reg){BANK_BM, 0u})
#define THAMES_REG_BM1  ((thames_reg){BANK_BM, 1u})
#define THAMES_REG_BM2  ((thames_reg){BANK_BM, 2u})
#define THAMES_REG_BM3  ((thames_reg){BANK_BM, 3u})
#define THAMES_REG_BM4  ((thames_reg){BANK_BM, 4u})
#define THAMES_REG_BM5  ((thames_reg){BANK_BM, 5u})
#define THAMES_REG_BM6  ((thames_reg){BANK_BM, 6u})
#define THAMES_REG_BM7  ((thames_reg){BANK_BM, 7u})
#define THAMES_REG_BM8  ((thames_reg){BANK_BM, 8u})
#define THAMES_REG_BM9  ((thames_reg){BANK_BM, 9u})
#define THAMES_REG_BM10 ((thames_reg){BANK_BM, 10u})
#define THAMES_REG_BM11 ((thames_reg){BANK_BM, 11u})
#define THAMES_REG_BM12 ((thames_reg){BANK_BM, 12u})
#define THAMES_REG_BM13 ((thames_reg){BANK_BM, 13u})
#define THAMES_REG_BM14 ((thames_reg){BANK_BM, 14u})
#define THAMES_REG_BM15 ((thames_reg){BANK_BM, 15u})
#define THAMES_REG_BM16 ((thames_reg){BANK_BM, 16u})
#define THAMES_REG_BM17 ((thames_reg){BANK_BM, 17u})
#define THAMES_REG_BM18 ((thames_reg){BANK_BM, 18u})
#define THAMES_REG_BM19 ((thames_reg){BANK_BM, 19u})
#define THAMES_REG_BM20 ((thames_reg){BANK_BM, 20u})
#define THAMES_REG_BM21 ((thames_reg){BANK_BM, 21u})
#define THAMES_REG_BM22 ((thames_reg){BANK_BM, 22u})
#define THAMES_REG_BM23 ((thames_reg){BANK_BM, 23u})
#define THAMES_REG_BM24 ((thames_reg){BANK_BM, 24u})
#define THAMES_REG_BM25 ((thames_reg){BANK_BM, 25u})
#define THAMES_REG_BM26 ((thames_reg){BANK_BM, 26u})
#define THAMES_REG_BM27 ((thames_reg){BANK_BM, 27u})
#define THAMES_REG_BM28 ((thames_reg){BANK_BM, 28u})
#define THAMES_REG_BM29 ((thames_reg){BANK_BM, 29u})
#define THAMES_REG_BM30 ((thames_reg){BANK_BM, 30u})
#define THAMES_REG_BM31 ((thames_reg){BANK_BM, 31u})

#define THAMES_REG_D0  ((thames_reg){BANK_D, 0u})
#define THAMES_REG_D1  ((thames_reg){BANK_D, 1u})
#define THAMES_REG_D2  ((thames_reg){BANK_D, 2u})
#define THAMES_REG_D3  ((thames_reg){BANK_D, 3u})
#define THAMES_REG_D4  ((thames_reg){BANK_D, 4u})
#define THAMES_REG_D5  ((thames_reg){BANK_D, 5u})
#define THAMES_REG_D6  ((thames_reg){BANK_D, 6u})
#define THAMES_REG_D7  ((thames_reg){BANK_D, 7u})
#define THAMES_REG_D8  ((thames_reg){BANK_D, 8u})
#define THAMES_REG_D9  ((thames_reg){BANK_D, 9u})
#define THAMES_REG_D10 ((thames_reg){BANK_D, 10u})
#define THAMES_REG_D11 ((thames_reg){BANK_D, 11u})
#define THAMES_REG_D12 ((thames_reg){BANK_D, 12u})
#define THAMES_REG_D13 ((thames_reg){BANK_D, 13u})
#define THAMES_REG_D14 ((thames_reg){BANK_D, 14u})
#define THAMES_REG_D15 ((thames_reg){BANK_D, 15u})
#define THAMES_REG_D16 ((thames_reg){BANK_D, 16u})
#define THAMES_REG_D17 ((thames_reg){BANK_D, 17u})
#define THAMES_REG_D18 ((thames_reg){BANK_D, 18u})
#define THAMES_REG_D19 ((thames_reg){BANK_D, 19u})
#define THAMES_REG_D20 ((thames_reg){BANK_D, 20u})
#define THAMES_REG_D21 ((thames_reg){BANK_D, 21u})
#define THAMES_REG_D22 ((thames_reg){BANK_D, 22u})
#define THAMES_REG_D23 ((thames_reg){BANK_D, 23u})
#define THAMES_REG_D24 ((thames_reg){BANK_D, 24u})
#define THAMES_REG_D25 ((thames_reg){BANK_D, 25u})
#define THAMES_REG_D26 ((thames_reg){BANK_D, 26u})
#define THAMES_REG_D27 ((thames_reg){BANK_D, 27u})
#define THAMES_REG_D28 ((thames_reg){BANK_D, 28u})
#define THAMES_REG_D29 ((thames_reg){BANK_D, 29u})
#define THAMES_REG_D30 ((thames_reg){BANK_D, 30u})
#define THAMES_REG_D31 ((thames_reg){BANK_D, 31u})

/* Vector register token-pasting macros: THAMES_REG_VBn, THAMES_REG_VBLn, THAMES_REG_VBMn */
#define THAMES_REG_VB0  ((thames_reg){BANK_VB, 0u})
#define THAMES_REG_VB1  ((thames_reg){BANK_VB, 1u})
#define THAMES_REG_VB2  ((thames_reg){BANK_VB, 2u})
#define THAMES_REG_VB3  ((thames_reg){BANK_VB, 3u})
#define THAMES_REG_VB4  ((thames_reg){BANK_VB, 4u})
#define THAMES_REG_VB5  ((thames_reg){BANK_VB, 5u})
#define THAMES_REG_VB6  ((thames_reg){BANK_VB, 6u})
#define THAMES_REG_VB7  ((thames_reg){BANK_VB, 7u})
#define THAMES_REG_VB8  ((thames_reg){BANK_VB, 8u})
#define THAMES_REG_VB9  ((thames_reg){BANK_VB, 9u})
#define THAMES_REG_VB10 ((thames_reg){BANK_VB, 10u})
#define THAMES_REG_VB11 ((thames_reg){BANK_VB, 11u})
#define THAMES_REG_VB12 ((thames_reg){BANK_VB, 12u})
#define THAMES_REG_VB13 ((thames_reg){BANK_VB, 13u})
#define THAMES_REG_VB14 ((thames_reg){BANK_VB, 14u})
#define THAMES_REG_VB15 ((thames_reg){BANK_VB, 15u})

#define THAMES_REG_VBL0  ((thames_reg){BANK_VBL, 0u})
#define THAMES_REG_VBL1  ((thames_reg){BANK_VBL, 1u})
#define THAMES_REG_VBL2  ((thames_reg){BANK_VBL, 2u})
#define THAMES_REG_VBL3  ((thames_reg){BANK_VBL, 3u})
#define THAMES_REG_VBL4  ((thames_reg){BANK_VBL, 4u})
#define THAMES_REG_VBL5  ((thames_reg){BANK_VBL, 5u})
#define THAMES_REG_VBL6  ((thames_reg){BANK_VBL, 6u})
#define THAMES_REG_VBL7  ((thames_reg){BANK_VBL, 7u})
#define THAMES_REG_VBL8  ((thames_reg){BANK_VBL, 8u})
#define THAMES_REG_VBL9  ((thames_reg){BANK_VBL, 9u})
#define THAMES_REG_VBL10 ((thames_reg){BANK_VBL, 10u})
#define THAMES_REG_VBL11 ((thames_reg){BANK_VBL, 11u})
#define THAMES_REG_VBL12 ((thames_reg){BANK_VBL, 12u})
#define THAMES_REG_VBL13 ((thames_reg){BANK_VBL, 13u})
#define THAMES_REG_VBL14 ((thames_reg){BANK_VBL, 14u})
#define THAMES_REG_VBL15 ((thames_reg){BANK_VBL, 15u})

#define THAMES_REG_VBM0  ((thames_reg){BANK_VBM, 0u})
#define THAMES_REG_VBM1  ((thames_reg){BANK_VBM, 1u})
#define THAMES_REG_VBM2  ((thames_reg){BANK_VBM, 2u})
#define THAMES_REG_VBM3  ((thames_reg){BANK_VBM, 3u})
#define THAMES_REG_VBM4  ((thames_reg){BANK_VBM, 4u})
#define THAMES_REG_VBM5  ((thames_reg){BANK_VBM, 5u})
#define THAMES_REG_VBM6  ((thames_reg){BANK_VBM, 6u})
#define THAMES_REG_VBM7  ((thames_reg){BANK_VBM, 7u})
#define THAMES_REG_VBM8  ((thames_reg){BANK_VBM, 8u})
#define THAMES_REG_VBM9  ((thames_reg){BANK_VBM, 9u})
#define THAMES_REG_VBM10 ((thames_reg){BANK_VBM, 10u})
#define THAMES_REG_VBM11 ((thames_reg){BANK_VBM, 11u})
#define THAMES_REG_VBM12 ((thames_reg){BANK_VBM, 12u})
#define THAMES_REG_VBM13 ((thames_reg){BANK_VBM, 13u})
#define THAMES_REG_VBM14 ((thames_reg){BANK_VBM, 14u})
#define THAMES_REG_VBM15 ((thames_reg){BANK_VBM, 15u})

/* Individual CUCR registers for MVC .C2 */
#define THAMES_REG_CUCR0 ((thames_reg){BANK_CUCR, 0u})
#define THAMES_REG_CUCR1 ((thames_reg){BANK_CUCR, 1u})
#define THAMES_REG_CUCR2 ((thames_reg){BANK_CUCR, 2u})
#define THAMES_REG_CUCR3 ((thames_reg){BANK_CUCR, 3u})
#define THAMES_REG_CUCR4 ((thames_reg){BANK_CUCR, 4u})
#define THAMES_REG_CUCR5 ((thames_reg){BANK_CUCR, 5u})
#define THAMES_REG_CUCR6 ((thames_reg){BANK_CUCR, 6u})
#define THAMES_REG_CUCR7 ((thames_reg){BANK_CUCR, 7u})
/* CUCR pair pseudo-registers for SEOPEN .C2:
 *   num encoding: high nibble = flags (1=group0, 2=group1, 3=group1+bit14),
 *                 low nibble  = cucr_pair field value.
 *   CUCR3:CUCR2 → 0x11, CUCR1:CUCR0 → 0x12,
 *   CUCR7:CUCR6 → 0x22, CUCR5:CUCR4 → 0x32 */
#define THAMES_REG_CUCR1_CUCR0 ((thames_reg){BANK_CUCR, 0x12u})
#define THAMES_REG_CUCR3_CUCR2 ((thames_reg){BANK_CUCR, 0x11u})
#define THAMES_REG_CUCR5_CUCR4 ((thames_reg){BANK_CUCR, 0x21u})
#define THAMES_REG_CUCR7_CUCR6 ((thames_reg){BANK_CUCR, 0x32u})

/* Control / special registers */
#define THAMES_REG_RP     ((thames_reg){BANK_RP, 0u})
#define THAMES_REG_TSC    ((thames_reg){BANK_TSC, 0u})
#define THAMES_REG_ECR525 ((thames_reg){BANK_ECR, 525u})
#define THAMES_REG_ECR541 ((thames_reg){BANK_ECR, 541u})

/* Predicate registers (for MV .P2) */
#define THAMES_REG_P0 ((thames_reg){BANK_PRED, 0u})
#define THAMES_REG_P1 ((thames_reg){BANK_PRED, 1u})
#define THAMES_REG_P2 ((thames_reg){BANK_PRED, 2u})
#define THAMES_REG_P3 ((thames_reg){BANK_PRED, 3u})
#define THAMES_REG_P4 ((thames_reg){BANK_PRED, 4u})
#define THAMES_REG_P5 ((thames_reg){BANK_PRED, 5u})
#define THAMES_REG_P6 ((thames_reg){BANK_PRED, 6u})
#define THAMES_REG_P7 ((thames_reg){BANK_PRED, 7u})

/* Streaming-address post-increment pseudo-registers (SA0++..SA3++) */
#define THAMES_REG_SA0PP ((thames_reg){BANK_SA, 0u})
#define THAMES_REG_SA1PP ((thames_reg){BANK_SA, 1u})
#define THAMES_REG_SA2PP ((thames_reg){BANK_SA, 2u})
#define THAMES_REG_SA3PP ((thames_reg){BANK_SA, 3u})

/* Streaming-engine pseudo-registers (no-advance and post-increment) */
#define THAMES_REG_SE0   ((thames_reg){BANK_SE, 0u})
#define THAMES_REG_SE1   ((thames_reg){BANK_SE, 1u})
#define THAMES_REG_SE0PP ((thames_reg){BANK_SE, 2u})
#define THAMES_REG_SE1PP ((thames_reg){BANK_SE, 3u})

/* PC pseudo-register for PC-relative addressing */
#define THAMES_REG_PC ((thames_reg){BANK_PC, 0u})

/* MMA unit selector tokens for token pasting: MMA0 → THAMES_MMA_MMA0 */
typedef enum {
   THAMES_MMA_MMA0 = 0,
   THAMES_MMA_MMA1,
} thames_mma;

/* ── instruction enum (one per distinct asm_* function) ──── */

enum thames_insn {
   THAMES_INSN_ADDAB,
   THAMES_INSN_ADDAB_P,
   THAMES_INSN_ADDAH,
   THAMES_INSN_ADDAW,
   THAMES_INSN_ADDD,
   THAMES_INSN_ADDD_P,
   THAMES_INSN_ADDKPC,
   THAMES_INSN_ADDKPC_P,
   THAMES_INSN_ADDW,
   THAMES_INSN_ADDW_P,
   THAMES_INSN_ANDD,
   THAMES_INSN_ANDW,
   THAMES_INSN_ANDW_P,
   THAMES_INSN_B,
   THAMES_INSN_BA,
   THAMES_INSN_BNL,
   THAMES_INSN_CALL,
   THAMES_INSN_CALLA,
   THAMES_INSN_CMPEQD,
   THAMES_INSN_CMPEQW,
   THAMES_INSN_CMPEQW_P,
   THAMES_INSN_CMPGED,
   THAMES_INSN_CMPGED_P,
   THAMES_INSN_CMPGEUD,
   THAMES_INSN_CMPGEW,
   THAMES_INSN_CMPGEW_P,
   THAMES_INSN_CMPGEUW,
   THAMES_INSN_CMPGEUW_P,
   THAMES_INSN_CMPGTD,
   THAMES_INSN_CMPGTD_I,
   THAMES_INSN_CMPGTD_P,
   THAMES_INSN_CMPGTUD,
   THAMES_INSN_CMPGTUW,
   THAMES_INSN_CMPGTUW_P,
   THAMES_INSN_CMPGTW,
   THAMES_INSN_CMPGTW_P,
   THAMES_INSN_DIVUW,
   THAMES_INSN_DIVW,
   THAMES_INSN_DIVW_P,
   THAMES_INSN_EXT,
   THAMES_INSN_EXTU,
   THAMES_INSN_EXT_P,
   THAMES_INSN_EXTUV,
   THAMES_INSN_EXTV,
   THAMES_INSN_EXTV_VB,
   THAMES_INSN_HWACLOSE,
   THAMES_INSN_HWALDA,
   THAMES_INSN_HWALDA_P,
   THAMES_INSN_HWALDAB,
   THAMES_INSN_HWALDAB_SE0PP_VBL,
   THAMES_INSN_HWALDAB_SE0PP_VBM,
   THAMES_INSN_HWALDAB_SE0PP_VB,
   THAMES_INSN_HWALDAB_VBL_SE1PP,
   THAMES_INSN_HWALDAB_SE0_SE1PP,
   THAMES_INSN_HWALDB,
   THAMES_INSN_HWALDB_P,
   THAMES_INSN_HWALDBC,
   THAMES_INSN_HWALDBC_VBL_SE,
   THAMES_INSN_HWALDBC_SE_VBL,
   THAMES_INSN_HWALDBC_SE,
   THAMES_INSN_HWALDC,
   THAMES_INSN_HWAOP,
   THAMES_INSN_HWAOP_P,
   THAMES_INSN_HWAOPEN,
   THAMES_INSN_HWAOPEN_P,
   THAMES_INSN_HWAOPXFER,
   THAMES_INSN_HWAOPXFER_A,
   THAMES_INSN_HWAOPXFER_MASK,
   THAMES_INSN_HWAOPXFER_MASK_P,
   THAMES_INSN_HWARCVS,
   THAMES_INSN_HWARCVS_P,
   THAMES_INSN_HWAXFER,
   THAMES_INSN_HWAXFERB,
   THAMES_INSN_HWAXFERH,
   THAMES_INSN_ILUTINITB,
   THAMES_INSN_ILUTINITB_P,
   THAMES_INSN_ILUTINITH,
   THAMES_INSN_ILUTRDHWAB,
   THAMES_INSN_ILUTRDHWAB_P,
   THAMES_INSN_ILUTRDHWAH,
   THAMES_INSN_LDB,
   THAMES_INSN_LDB_R,
   THAMES_INSN_MASKB_S,
   THAMES_INSN_MASKB_IMM,
   THAMES_INSN_MASKB_PSA,
   THAMES_INSN_MASKH_PSA,
   THAMES_INSN_LDD,
   THAMES_INSN_LDD_R,
   THAMES_INSN_LDH,
   THAMES_INSN_LDH_R,
   THAMES_INSN_LDUB,
   THAMES_INSN_LDUB_POST,
   THAMES_INSN_LDUB_R,
   THAMES_INSN_LDUH,
   THAMES_INSN_LDUW,
   THAMES_INSN_LDUW_R,
   THAMES_INSN_LDUW_SA1,
   THAMES_INSN_LDW,
   THAMES_INSN_LDW_R,
   THAMES_INSN_MODUW,
   THAMES_INSN_MODDW,
   THAMES_INSN_MODW,
   THAMES_INSN_MPYDD,
   THAMES_INSN_MPYHW,
   THAMES_INSN_MPYSUHW,
   THAMES_INSN_MPYWW,
   THAMES_INSN_MPYWW_P,
   THAMES_INSN_MV,
   THAMES_INSN_MV_P,
   THAMES_INSN_MVC,
   THAMES_INSN_MVC_P,
   THAMES_INSN_MVDLY2,
   THAMES_INSN_MVDLY3,
   THAMES_INSN_MVDLY4,
   THAMES_INSN_MVK32,
   THAMES_INSN_MVK64,
   THAMES_INSN_MVK64_P,
   THAMES_INSN_MVKU32,
   THAMES_INSN_MVKU32_P,
   THAMES_INSN_NOP,
   THAMES_INSN_NLCINITW,
   THAMES_INSN_ORD,
   THAMES_INSN_ORD_P,
   THAMES_INSN_ORW,
   THAMES_INSN_ORW_P,
   THAMES_INSN_PROT,
   THAMES_INSN_PROTCLR,
   THAMES_INSN_PACKW,
   THAMES_INSN_RET,
   THAMES_INSN_SEBRK,
   THAMES_INSN_SEBRK_P,
   THAMES_INSN_SABRK,
   THAMES_INSN_SABRK_M2,
   THAMES_INSN_SACLOSE,
   THAMES_INSN_SAOPEN,
   THAMES_INSN_SAOPEN_P,
   THAMES_INSN_SAOPEN_VBM0,
   THAMES_INSN_SECLOSE,
   THAMES_INSN_SEOPEN,
   THAMES_INSN_SEOPEN_P,
   THAMES_INSN_SHLD,
   THAMES_INSN_SHLD_I,
   THAMES_INSN_SHLD_I_P,
   THAMES_INSN_SHLW,
   THAMES_INSN_SHLW_P,
   THAMES_INSN_SHRD,
   THAMES_INSN_SHRD_I,
   THAMES_INSN_SHRD_P,
   THAMES_INSN_SHRUW,
   THAMES_INSN_SHRUW_P,
   THAMES_INSN_SHRUW_R,
   THAMES_INSN_SHRUD,
   THAMES_INSN_SHRUD_I,
   THAMES_INSN_SHRUD_P,
   THAMES_INSN_SHRUD_I_P,
   THAMES_INSN_SHRW,
   THAMES_INSN_SHRW_P,
   THAMES_INSN_SLDD,
   THAMES_INSN_SLDUB,
   THAMES_INSN_SLDUW,
   THAMES_INSN_STB,
   THAMES_INSN_STB_DR,
   THAMES_INSN_STD,
   THAMES_INSN_STH,
   THAMES_INSN_STH_DR,
   THAMES_INSN_STKD,
   THAMES_INSN_STKW,
   THAMES_INSN_STW,
   THAMES_INSN_SUBAB,
   THAMES_INSN_SUBAB_P,
   THAMES_INSN_SUBAH,
   THAMES_INSN_SUBAH_P,
   THAMES_INSN_SUBD,
   THAMES_INSN_SUBD_P,
   THAMES_INSN_SUBRW,
   THAMES_INSN_SUBRW_P,
   THAMES_INSN_SUBRD,
   THAMES_INSN_SUBRD_P,
   THAMES_INSN_SUBW,
   THAMES_INSN_SUBW_P,
   THAMES_INSN_SYSCALL,
   THAMES_INSN_TICK,
   THAMES_INSN_UNPROT,
   THAMES_INSN_VABSB,
   THAMES_INSN_VABSB_P,
   THAMES_INSN_VABSH,
   THAMES_INSN_VABSH_P,
   THAMES_INSN_VADDSP,
   THAMES_INSN_VADDW,
   THAMES_INSN_VMAXSP,
   THAMES_INSN_VMINSP,
   THAMES_INSN_VMPYSP,
   THAMES_INSN_VMPYWW,
   THAMES_INSN_VBUNPKWU,
   THAMES_INSN_VWUNPKDL,
   THAMES_INSN_VWUNPKDH,
   THAMES_INSN_VMPYDD,
   THAMES_INSN_VSHRRD,
   THAMES_INSN_VSHRRW,
   THAMES_INSN_VSHRRW_I,
   THAMES_INSN_VSHLW_I,
   THAMES_INSN_VPACKW,
   THAMES_INSN_VSPACKWH,
   THAMES_INSN_VSPACKUHB,
   THAMES_INSN_VANDW,
   THAMES_INSN_VDUPB,
   THAMES_INSN_VDUPH,
   THAMES_INSN_VDUPW,
   THAMES_INSN_VCMPLTSP,
   THAMES_INSN_VSPTRUNC,
   THAMES_INSN_VINTSP,
   THAMES_INSN_VGETUB,
   THAMES_INSN_VGETUB_P,
   THAMES_INSN_VGETUH,
   THAMES_INSN_VGETUW,
   THAMES_INSN_VLMBD1D,
   THAMES_INSN_VLLMV,
   THAMES_INSN_VHLMV,
   THAMES_INSN_VLD32B,
   THAMES_INSN_VLD16B_PI,
   THAMES_INSN_VLD32B_PI,
   THAMES_INSN_VLD32B_SA,
   THAMES_INSN_VLD32B_SA1,
   THAMES_INSN_VLD32B_SA2,
   THAMES_INSN_VLD16H,
   THAMES_INSN_VLD16H_SA2PI,
   THAMES_INSN_VLD32B_P,
   THAMES_INSN_VLD32B_SA_P,
   THAMES_INSN_VLD32B_SA2_P,
   THAMES_INSN_VLD4D,
   THAMES_INSN_VLD4D_SA1PI,
   THAMES_INSN_VLD2D,
   THAMES_INSN_VLD4D_P,
   THAMES_INSN_VLD8W,
   THAMES_INSN_VLD8W_OFF,
   THAMES_INSN_VLD8W_P,
   THAMES_INSN_VLDDUP32B,
   THAMES_INSN_VLDDUP32B_D2,
   THAMES_INSN_VLDDUP4D,
   THAMES_INSN_VLDDUP4D_D2,
   THAMES_INSN_VLDDUP16H,
   THAMES_INSN_VLDDUP8W,
   THAMES_INSN_VLDDUP32B_P,
   THAMES_INSN_VMAXW,
   THAMES_INSN_VMINW,
   THAMES_INSN_VMAXUH,
   THAMES_INSN_VMINUH,
   THAMES_INSN_VMAXH,
   THAMES_INSN_VMINH,
   THAMES_INSN_VMV,
   THAMES_INSN_VMV_P,
   THAMES_INSN_VMVK32,
   THAMES_INSN_VORW,
   THAMES_INSN_VORW_P,
   THAMES_INSN_VPACKP2,
   THAMES_INSN_VPERM,
   THAMES_INSN_VPERM4,
   THAMES_INSN_VHPACKL,
   THAMES_INSN_VPACKL4,
   THAMES_INSN_VPUTB,
   THAMES_INSN_VPUTB_P,
   THAMES_INSN_VPUTD,
   THAMES_INSN_VPUTD_P,
   THAMES_INSN_VPUTH,
   THAMES_INSN_VPUTH_P,
   THAMES_INSN_VPUTW,
   THAMES_INSN_VPUTW_P,
   THAMES_INSN_VSHLW,
   THAMES_INSN_VSHLW_P,
   THAMES_INSN_VSHLW_SCALAR,
   THAMES_INSN_VSHRUW,
   THAMES_INSN_VSHRM1B,
   THAMES_INSN_VSHRM1B_P,
   THAMES_INSN_VSHRM2B,
   THAMES_INSN_VSHRM4B,
   THAMES_INSN_VSHRW,
   THAMES_INSN_VSHRW_VEC,
   THAMES_INSN_VSHRW_SCALAR,
   THAMES_INSN_VSEL,
   THAMES_INSN_VST16H,
   THAMES_INSN_VST16H_OFF,
   THAMES_INSN_VST2D,
   THAMES_INSN_VST2D_P,
   THAMES_INSN_VST32B,
   THAMES_INSN_VST32B_PI,
   THAMES_INSN_VST32B_SA,
   THAMES_INSN_VST32B_SA_P,
   THAMES_INSN_VSTP32B,
   THAMES_INSN_VSTP16B,
   THAMES_INSN_VSTP16H,
   THAMES_INSN_VSTP32B_P,
   THAMES_INSN_VST4D,
   THAMES_INSN_VST4D_P,
   THAMES_INSN_VST8W,
   THAMES_INSN_VST8W_SA0PP,
   THAMES_INSN_VSTBSVPACKL,
   THAMES_INSN_VSTHSVPACKL,
   THAMES_INSN_VSTWSVPACKB,
   THAMES_INSN_VXORW,
   THAMES_INSN_VXORW_P,
   THAMES_INSN_XORD,
   THAMES_INSN_XORD_P,
   THAMES_INSN_XORW,
   THAMES_INSN_XORW_P,
   THAMES_INSN_XORW_REG,
   THAMES_INSN__COUNT
};

/* ── deferred instruction slot ───────────────────────────── */

/* Bit flag: when set in cstx0_constant or cstx1_constant, indicates that
 * the CSTX header is needed (even if the constant value itself is 0).
 */
#define THAMES_CSTX_PRESENT 0x80000000u

/* Encoded instruction + optional CSTX constants.
 * Returned by every asm_*() encoder.
 *
 * cstx0_constant / cstx1_constant:
 *   0                          = no CSTX header on this slot
 *   THAMES_CSTX_PRESENT | C   = emit CSTX header with 27-bit constant C
 */
typedef struct {
   uint32_t word;           /* encoded instruction word */
   uint32_t cstx0_constant; /* CSTX0 slot (L1/S1/S2/D2 side) */
   uint32_t cstx1_constant; /* CSTX1 slot (D1/L2 side) */
   uint8_t ccext_pred;      /* 0=none, else CCEXT0 nibble (2=[A0], 3=[!A0], …) */
} thames_encoded;

struct insn_slot {
   enum thames_insn insn;
   int64_t params[12];
   uint32_t packet_continue;
   uint8_t ccext_pred; /* 0=none, 2=[A0], 3=[!A0], 4=[A1], … */
};

/* ── packet-level state ──────────────────────────────────── */
/* Instruction macros store into slots[].  packet_flush() encodes them
 * all at once when the last slot in the packet is written.
 */
struct packet_state {
   struct insn_slot slots[24];
   uint32_t count;
};

/* Defined in packet_dispatch.c — encodes all accumulated slots and
 * writes the resulting words to buf, then clears state.
 */
void packet_flush(struct packet_state *ps, struct thames_kernel_buffer *buf);

/* ── slot-store helper macros ────────────────────────────── */

#define _SLOT_BEGIN(e)                                                                                                 \
    (packet_state.slots[packet_state.count].insn = (e)

#define _SLOT_P(n, v) , packet_state.slots[packet_state.count].params[n] = (int64_t)(v)

#define _SLOT_PC(pc)                                                                                                   \
    , packet_state.slots[packet_state.count].packet_continue = (uint32_t)(pc) \
    , packet_state.count++)

/* Helper: determine unit side (0 = side-0, 1 = side-1). */
static inline int
thames_unit_side(thames_unit u)
{
   switch (u) {
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
   case THAMES_UNIT_D2:
   case THAMES_UNIT_D2X:
   case THAMES_UNIT_N2:
   case THAMES_UNIT_N2X:
   case THAMES_UNIT_C2:
   case THAMES_UNIT_C2X:
      return 1;
   default:
      return 0;
   }
}

/* Helper: determine CSTX slot for a unit (0 = CSTX0, 1 = CSTX1, -1 = unknown).
 *
 * The mapping is:
 *   CSTX0: L1, S2, D2, M2  (and cross variants)
 *   CSTX1: L2, S1, D1, M1  (and cross variants)
 */
static inline int
thames_cstx_slot(thames_unit u)
{
   switch (u) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
   case THAMES_UNIT_D2:
   case THAMES_UNIT_D2X:
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
   case THAMES_UNIT_N2:
   case THAMES_UNIT_N2X:
      return 0;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
   case THAMES_UNIT_D1:
   case THAMES_UNIT_D1X:
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M1X:
   case THAMES_UNIT_N1:
   case THAMES_UNIT_N1X:
      return 1;
   default:
      return -1;
   }
}

/* Helper: determine CCEXT slot for a unit.
 *
 * Returns (is_ccext1, slot_index).  slot_index is 0-5 within the
 * appropriate CCEXT word; -1 means the unit has no CCEXT slot (e.g. B1
 * encodes its predicate in the instruction word).
 *
 * CCEXT0 (base 0x1d):  L1=0, L2=1, S1=2, S2=3, D1=4, D2=5
 * CCEXT1 (base 0x5d):  M1=0, M2=1, C2=2
 */
static inline void
thames_ccext_slot(thames_unit u, int *is_ccext1, int *slot)
{
   *is_ccext1 = 0;
   switch (u) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
      *slot = 0;
      return;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      *slot = 1;
      return;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S1X:
      *slot = 2;
      return;
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      *slot = 3;
      return;
   case THAMES_UNIT_D1:
   case THAMES_UNIT_D1X:
      *slot = 4;
      return;
   case THAMES_UNIT_D2:
   case THAMES_UNIT_D2X:
      *slot = 5;
      return;
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M1X:
      *is_ccext1 = 1;
      *slot = 0;
      return;
   case THAMES_UNIT_N1:
   case THAMES_UNIT_N1X:
      *is_ccext1 = 1;
      *slot = 4;
      return;
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
      *is_ccext1 = 1;
      *slot = 1;
      return;
   case THAMES_UNIT_N2:
   case THAMES_UNIT_N2X:
      *is_ccext1 = 1;
      *slot = 5;
      return;
   case THAMES_UNIT_C2:
   case THAMES_UNIT_C2X:
      *is_ccext1 = 1;
      *slot = 2;
      return;
   case THAMES_UNIT_P2:
      *is_ccext1 = 1;
      *slot = 3;
      return; /* P2 has its own CCEXT1 slot 3 */
   default:
      *slot = -1;
      return;
   }
}

/* Build a thames_encoded with a CSTX constant on the correct slot for `unit`.
 * `cstx_constant` is the 27-bit upper portion of the extended immediate.
 */
static inline thames_encoded
thames_make_cstx(uint32_t word, thames_unit unit, uint32_t cstx_constant)
{
   thames_encoded r = {word, 0, 0};
   uint32_t val = THAMES_CSTX_PRESENT | (cstx_constant & 0x7FFFFFFu);
   int slot = thames_cstx_slot(unit);
   if (slot == 0)
      r.cstx0_constant = val;
   else
      r.cstx1_constant = val;
   return r;
}

/* The 6-bit vector-register field every vector load and store shares.
 * Only the first four of each local file are encodable: 0x34 + 4 is AM0,
 * not VBL4, so a higher number has no encoding and returns 0 (never a
 * valid field; the minimum is 0x10). */
static inline uint32_t
c7x_vec_reg_field(thames_reg r)
{
   if ((r.bank == BANK_VBL || r.bank == BANK_VBM) && r.num > 3u)
      return 0u;
   if (r.bank == BANK_VBL)
      return 0x34u + r.num;
   if (r.bank == BANK_VBM)
      return 0x3cu + r.num;
   if (r.bank == BANK_VB)
      return 0x10u + r.num;
   return 0u;
}

/* The register-file nibble that most three-operand instructions carry for
 * each operand: bits 3:2 name the register file, bits 1:0 the group of four
 * registers inside it, and the low two bits of the register number live
 * elsewhere in the word.
 *
 * Two encodings of the file half exist.  A wide nibble gives the L files a
 * code of their own; a narrow one is a bit short and puts the L and M files
 * on the same code.  Which of the two a given field uses is a property of
 * that field, not of the register, so both are spelled out here.
 *
 * A bank that is not a general register file, and a number past the fifteen
 * the two group bits can reach, have no nibble at all.  Returning 0 for them
 * would name A0 or VB0 instead — an instruction that reads a register
 * nothing wrote, with no fault and no hang.
 */
#define C7X_BANK_HI_INVALID 0xFFFFFFFFu

static inline uint32_t
c7x_bank_is_long(uint32_t bank)
{
   return (bank == BANK_AL || bank == BANK_BL || bank == BANK_VBL) ? 1u : 0u;
}

static inline uint32_t
c7x_bank_is_mid(uint32_t bank)
{
   return (bank == BANK_AM || bank == BANK_BM || bank == BANK_VBM) ? 1u : 0u;
}

static inline uint32_t
c7x_bank_is_d(uint32_t bank)
{
   return (bank == BANK_D) ? 1u : 0u;
}

static inline uint32_t
c7x_bank_is_base(uint32_t bank)
{
   return (bank == BANK_A || bank == BANK_B || bank == BANK_VB) ? 1u : 0u;
}

static inline uint32_t
c7x_bank_is_vector(uint32_t bank)
{
   return (bank == BANK_VB || bank == BANK_VBL || bank == BANK_VBM) ? 1u : 0u;
}

static inline uint32_t
c7x_bank_hi_group(thames_reg r)
{
   return (r.num > 15u) ? C7X_BANK_HI_INVALID : (r.num >> 2);
}

static inline uint32_t
c7x_bank_hi_wide(thames_reg r)
{
   uint32_t group = c7x_bank_hi_group(r);
   if (group == C7X_BANK_HI_INVALID)
      return C7X_BANK_HI_INVALID;
   if (c7x_bank_is_long(r.bank))
      return 0xCu | group;
   if (c7x_bank_is_mid(r.bank))
      return 0x8u | group;
   if (c7x_bank_is_d(r.bank))
      return 0x4u | group;
   if (c7x_bank_is_base(r.bank))
      return group;
   return C7X_BANK_HI_INVALID;
}

static inline uint32_t
c7x_bank_hi_narrow(thames_reg r)
{
   uint32_t group = c7x_bank_hi_group(r);
   if (group == C7X_BANK_HI_INVALID)
      return C7X_BANK_HI_INVALID;
   if (c7x_bank_is_long(r.bank) || c7x_bank_is_mid(r.bank))
      return 0x8u | group;
   if (c7x_bank_is_d(r.bank))
      return 0x4u | group;
   if (c7x_bank_is_base(r.bank))
      return group;
   return C7X_BANK_HI_INVALID;
}

/* The wide nibble of an operand that reaches only the vector files. */
static inline uint32_t
c7x_vec_bank_hi(thames_reg r)
{
   return c7x_bank_is_vector(r.bank) ? c7x_bank_hi_wide(r) : C7X_BANK_HI_INVALID;
}

/* The wide nibble of an operand that reaches only the scalar files. */
static inline uint32_t
c7x_scalar_bank_hi_wide(thames_reg r)
{
   return c7x_bank_is_vector(r.bank) ? C7X_BANK_HI_INVALID : c7x_bank_hi_wide(r);
}

/* The 6-bit register field of a .C2/.N2 vector ALU operand.
 *
 * A destination reaches all three vector files.  A source reaches VB, the
 * second vector file the unit is wired to — VBM on .C2/.N2 — and the
 * streaming engine; 0x30 is a destination-only bank code there, so a VBL
 * source has no encoding at all. */
#define C7X_VEC_ALU_FIELD_INVALID 0xFFFFFFFFu

static inline uint32_t
c7x_vec_alu_dst_field(thames_reg r)
{
   if (r.bank == BANK_VB)
      return (r.num < 16u) ? r.num : C7X_VEC_ALU_FIELD_INVALID;
   if (r.bank == BANK_VBM)
      return (r.num < 8u) ? 0x20u + r.num : C7X_VEC_ALU_FIELD_INVALID;
   if (r.bank == BANK_VBL)
      return (r.num < 8u) ? 0x30u + r.num : C7X_VEC_ALU_FIELD_INVALID;
   return C7X_VEC_ALU_FIELD_INVALID;
}

static inline uint32_t
c7x_vec_alu_src_field(thames_reg r)
{
   if (r.bank == BANK_VB)
      return (r.num < 16u) ? r.num : C7X_VEC_ALU_FIELD_INVALID;
   if (r.bank == BANK_VBM)
      return (r.num < 8u) ? 0x20u + r.num : C7X_VEC_ALU_FIELD_INVALID;
   if (r.bank == BANK_SE)
      return (r.num < 4u) ? 0x3cu + r.num : C7X_VEC_ALU_FIELD_INVALID;
   return C7X_VEC_ALU_FIELD_INVALID;
}

/* The functional unit selects which vector sub-bank an operand may name
 * beyond VB: the L- and S-side units reach VBL, the N-, M- and C-side units
 * reach VBM.  An operand naming the other sub-bank has no encoding on that
 * unit, so an encoder that admits a second vector file
 * gates the bank on this rule rather than accepting whichever the caller
 * passed. */
static inline uint32_t
thames_unit_alt_vec_bank(thames_unit u)
{
   switch (u) {
   case THAMES_UNIT_M1:
   case THAMES_UNIT_M1X:
   case THAMES_UNIT_M2:
   case THAMES_UNIT_M2X:
   case THAMES_UNIT_N1:
   case THAMES_UNIT_N1X:
   case THAMES_UNIT_N2:
   case THAMES_UNIT_N2X:
   case THAMES_UNIT_C2:
   case THAMES_UNIT_C2X:
      return BANK_VBM;
   default:
      return BANK_VBL;
   }
}

#endif
