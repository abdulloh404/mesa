/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// NLCINITW — Nested Loop Controller Init (Word).
// S1/S1X only. Opcode constant: 0x288 at bits[13:4].
//
// Reference:
//   NLCINITW .S1X B3,0x1,0 → 0x0414e884
//
// Layout:
//   bit[0]     = packet_continue
//   bits[3:1]  = 2 (unit_code for S1)
//   bits[13:4] = 0x288 (opcode)
//   bits[17:14]= src_reg number
//   bit[18]    = cross_path (1 for .S1X)
//   bit[19]    = src_long (1 for AL/BL registers)
//   bits[25:20]= imm1 (6-bit)
//   bits[31:26]= imm2 + 1 (encoded)

#include "nlcinitw.h"
#include "asm_common.h"
#include "c7x_encoder.h"

thames_encoded
asm_NLCINITW(thames_unit unit, thames_reg src, uint32_t imm1, uint32_t imm2, uint32_t packet_continue)
{
   /* S1/S1X only */
   uint32_t cross = 0u;
   if (unit == THAMES_UNIT_S1X) {
      cross = 1u;
   } else if (unit != THAMES_UNIT_S1) {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){
      c7x_encode_nlcinitw((c7x_nlcinitw_fields){.imm2_p1 = (imm2 + 1u) & 0x3Fu,
                                                .imm1 = imm1 & 0x3Fu,
                                                .src_long = (src.bank == BANK_AL || src.bank == BANK_BL) ? 1u : 0u,
                                                .cross = cross,
                                                .src_num = src.num & 0xFu,
                                                .packet_continue = packet_continue}),
      0, 0};
}
