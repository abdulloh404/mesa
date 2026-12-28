/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

//
// Instruction: ILUTRDHWAB .S2 0, MMA0, dst
//   dst – VB0..VB15 or VBL0..VBL15
//
// All fields but the destination are constant.
// The base word (dest=0, i.e. VB0, pc=0) is 0x00002be6.
// The destination is a 6-bit field at [31:26]: its top four bits are the
// wide register-file nibble, its low two bits the register number's low two
// bits.  A four-bit field would drop the latter, mis-encoding every dst but
// VB0/4/8/12.

#include "ilutrdhwab.h"
#include "asm_common.h"
#include "c7x_encoder.h"

thames_encoded
asm_ILUTRDHWAB(thames_reg dst, uint32_t packet_continue)
{
   uint32_t hi = c7x_vec_bank_hi(dst);
   if (hi == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_ilutrdhwab((c7x_ilutrdhwab_fields){.dest = (hi << 2) | (dst.num & 0x3u),
                                                                         .packet_continue = packet_continue}),
                           0};
}
