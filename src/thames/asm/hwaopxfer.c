/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWAOPXFER - Execute MMA operation and transfer the result

#include "hwaopxfer.h"
#include "c7x_encoder.h"

static int
a_source_is_valid(uint32_t a_source)
{
   return a_source == C7X_MMA_A_SOURCE_LDA || (a_source >= C7X_MMA_A_SOURCE_SA0 && a_source <= C7X_MMA_A_SOURCE_SA3) ||
          (a_source >= C7X_MMA_A_SOURCE_SA0ADV && a_source <= C7X_MMA_A_SOURCE_SA3ADV);
}

/* The column-flow execs operate-and-transfer on .M1.  It shares every
 * operand field with .S1; only the fixed opcode/unit bits differ (…008
 * against .S1's …064), and they sit clear of every variable field, so a
 * word built on the .S1 base retargets to .M1 by swapping the two
 * constants. */
static uint32_t
hwaopxfer_retarget(thames_unit unit, uint32_t s1_word)
{
   if (unit == THAMES_UNIT_M1)
      return (s1_word & ~0x01f00064u) | 0x00100008u;
   return s1_word;
}

/* Plain form: HWAOPXFER .S1/.M1 [SAn] — operate and transfer with no PSA mask */
thames_encoded
asm_HWAOPXFER_A(thames_unit unit, uint32_t a_source, uint32_t packet_continue)
{
   if ((unit != THAMES_UNIT_S1 && unit != THAMES_UNIT_M1) || !a_source_is_valid(a_source)) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t word = c7x_encode_hwaopxfer((c7x_hwaopxfer_fields){
      .xfer_size = C7X_HWAOPXFER_SIZE_NONE,
      .a_source_select = a_source,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   return (thames_encoded){hwaopxfer_retarget(unit, word), 0};
}

thames_encoded
asm_HWAOPXFER(thames_unit unit, uint32_t packet_continue)
{
   return asm_HWAOPXFER_A(unit, C7X_MMA_A_SOURCE_LDA, packet_continue);
}

/* Mask form: HWAOPXFERB/H .S1 a_source,MMA_ANY,PSAx[++] */
thames_encoded
asm_HWAOPXFER_MASK(thames_unit unit, uint32_t is_halfword, uint32_t a_source, uint32_t xfer_mask,
                   uint32_t packet_continue)
{
   if ((unit != THAMES_UNIT_S1 && unit != THAMES_UNIT_M1) || !a_source_is_valid(a_source)) {
      return THAMES_ENCODING_FAIL();
   }
   /* xfer_mask valid range: PSA0(4)..PSA3ADV(15) */
   if (xfer_mask < C7X_XFER_MASK_PSA0 || xfer_mask > C7X_XFER_MASK_PSA3ADV) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t word = c7x_encode_hwaopxfer((c7x_hwaopxfer_fields){
      .xfer_size = is_halfword ? C7X_HWAOPXFER_SIZE_HALFWORD : C7X_HWAOPXFER_SIZE_BYTE,
      .advance = (xfer_mask >> 3) & 1u,
      .mask_enable = 1u,
      .psa_num = xfer_mask & 3u,
      .a_source_select = a_source,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   return (thames_encoded){hwaopxfer_retarget(unit, word), 0};
}
