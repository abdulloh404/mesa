/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_VINT_COMMON_H
#define C7X_VINT_COMMON_H

#include <stdint.h>

#include "asm_types.h"

/* Operand fields shared by every integer vector ALU instruction whose
 * operands this file encodes.  The fields are six bits wide.
 *
 * A destination reaches all three vector files:
 *     VB n -> n,  VBM n -> 0x20 + n,  VBL n -> 0x30 + n
 *
 * A source has one bit for the file, so it reaches VB, one further vector
 * file, and the streaming engine:
 *     VB n -> n,  extra file n -> 0x20 + n,  SEn -> 0x3c + n
 * The further file is the one the unit is wired to: VBL on .L2/.S2, VBM on
 * .M2/.N2/.C2.  Naming the other one is rejected rather than encoded as its
 * twin, which is what the bare field arithmetic would otherwise do.
 *
 * The streaming-engine codes run SE0, SE1, SE0++, SE1++, which is the order
 * BANK_SE numbers them in. */

#define THAMES_VINT_BAD 0xffffffffu

static inline uint32_t
vint_dst_field(thames_reg r)
{
   switch (r.bank) {
   case BANK_VB:
      return (r.num < 16u) ? r.num : THAMES_VINT_BAD;
   case BANK_VBM:
      return (r.num < 8u) ? 0x20u + r.num : THAMES_VINT_BAD;
   case BANK_VBL:
      return (r.num < 8u) ? 0x30u + r.num : THAMES_VINT_BAD;
   default:
      return THAMES_VINT_BAD;
   }
}

static inline uint32_t
vint_src_field(thames_reg r, uint32_t extra_bank)
{
   if (r.bank == BANK_VB)
      return (r.num < 16u) ? r.num : THAMES_VINT_BAD;
   if (r.bank == BANK_SE)
      return (r.num < 4u) ? 0x3cu + r.num : THAMES_VINT_BAD;
   if (r.bank == extra_bank)
      return (r.num < 8u) ? 0x20u + r.num : THAMES_VINT_BAD;
   return THAMES_VINT_BAD;
}

#endif
