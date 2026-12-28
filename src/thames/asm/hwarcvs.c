/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWARCVS encoder.

#include "hwarcvs.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWARCVS(thames_unit unit, thames_reg dst, uint32_t packet_continue)
{
   /* The column-flow execs receive on .M2; the operand fields sit at the
    * same bit positions as on .S2, so only the unit constant differs
    * (0x000000ca against .S2's 0x01e000a6). */
   if (unit != THAMES_UNIT_S2 && unit != THAMES_UNIT_M2) {
      return THAMES_ENCODING_FAIL();
   }

   /* Map bank to HWARCVS dst_type encoding: VB=0, VBM=2, VBL=3 */
   uint32_t dst_type;
   if (dst.bank == BANK_VBL) {
      dst_type = C7X_HWARCVS_DST_TYPE_VBL;
   } else if (dst.bank == BANK_VBM) {
      dst_type = C7X_HWARCVS_DST_TYPE_RESERVED2; /* VBM */
   } else if (dst.bank == BANK_VB) {
      dst_type = C7X_HWARCVS_DST_TYPE_VB;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   /* The register number is a 4-bit field at bits[29:26] for every bank —
    * VB0 to VB15 — below the 2-bit dst_type at bits[31:30].  A number past
    * 15 would otherwise wrap onto another register of the same bank, a wrong
    * answer with no fault behind it. */
   if (dst.num > 15u) {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t word;
   if (unit == THAMES_UNIT_M2)
      word = 0x000000cau | (dst_type << 30) | (packet_continue ? 1u : 0u);
   else
      word = c7x_encode_hwarcvs((c7x_hwarcvs_fields){
         .dst_type = dst_type,
         .packet_continue = packet_continue ? 1u : 0u,
      });
   word |= ((dst.num & 0xFu) << 26);
   return (thames_encoded){word, 0};
}