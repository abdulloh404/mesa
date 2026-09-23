/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// VLMBD1D — Vector Leftmost Bit Detect (scalar → VBL).
// Uses L-unit vector layout (same as VMV/EXTV).
// Encoded for .L2X only. Opcode constant: low6 = 0x0E.
//
// Examples:
//   VLMBD1D .L2X A5,VBL0 → 0xc18540e2
//   VLMBD1D .L2X A2,VBL1 → 0xc58480e2

#include "vlmbd1d.h"
#include "asm_common.h"
#include "c7x_encoder.h"

static uint32_t
vlmbd1d_src_index(thames_unit unit, uint32_t bank, uint32_t num)
{
   if ((unit == THAMES_UNIT_L2X || unit == THAMES_UNIT_L1X) && (bank == BANK_A || bank == BANK_B))
      return 16u + num;
   if (bank == BANK_A || bank == BANK_B)
      return num;
   return 0xffffffffu;
}

thames_encoded
asm_VLMBD1D(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   /* .L2/.L2X only; dst must be VBL */
   if (dst.bank != BANK_VBL)
      return THAMES_ENCODING_FAIL();

   uint32_t src_idx = vlmbd1d_src_index(unit, src.bank, src.num);
   if (src_idx == 0xffffffffu)
      return THAMES_ENCODING_FAIL();

   uint32_t dst_num = dst.num;

   uint32_t mid6 = (src_idx % 4u) << 4;
   uint32_t high6 = src_idx / 4u;
   uint32_t opcode = 0x06u + ((dst_num & 3u) << 4);
   uint32_t top4 = 0x0Cu + dst_num / 4u;
   uint32_t unit_code = (unit == THAMES_UNIT_L1 || unit == THAMES_UNIT_L1X) ? 0u : 1u;

   return (thames_encoded){c7x_encode_vlmbd1d((c7x_vlmbd1d_fields){
                              .unknown_top4 = top4,
                              .opcode = opcode,
                              .operand_high6 = high6,
                              .operand_mid6 = mid6,
                              .unit = unit_code,
                              .packet_continue = packet_continue & 1u,
                           }),
                           0, 0};
}
