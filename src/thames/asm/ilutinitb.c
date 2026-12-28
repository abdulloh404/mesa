/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

//
// Instruction: ILUTINITB .S2/.S2X <src>,VBL0,0
//   src – a scalar register holding the table base pointer.
//
// The base pointer register occupies bits [19:14]: a four-bit number at
// [17:14] and a side selector at [19:18] — bit 18 for an A-side operand read
// across the path (.S2X), bit 19 for a B low (BL) operand, neither for a B
// operand.  Only the source and the packet-continue bit vary; the table
// destination (VBL0) and index (0) are fixed.  The base word (src B0, pc=0)
// is 0x02003ac6.

#include "ilutinitb.h"
#include "c7x_encoder.h"

thames_encoded
asm_ILUTINITB(thames_reg src, uint32_t packet_continue)
{
   uint32_t src_a = 0u, src_bl = 0u;
   switch (src.bank) {
   case BANK_A:
      src_a = 1u;
      break;
   case BANK_BL:
      src_bl = 1u;
      break;
   case BANK_B:
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }
   return (thames_encoded){c7x_encode_ilutinitb((c7x_ilutinitb_fields){.src_num = src.num,
                                                                       .src_a = src_a,
                                                                       .src_bl = src_bl,
                                                                       .packet_continue = packet_continue}),
                           0};
}
