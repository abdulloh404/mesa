/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Supports L1, L2, S1, S2 units.
// Bit layout:
//   [31:28] dst_hi  = wide register-file nibble of dst
//   [27:26] dst_lo  = dst.num & 3
//   [25:20] 0
//   [19:16] src_hi  = base/long register-file nibble of src
//   [15:14] src_lo  = src.num & 3
//   [13:6]  0
//   [5]     1  (opcode base)
//   [4:1]   unit_code (L1=0, L2=1, S1=2, S2=3)
//   [0]     packet_continue
//
// The destination carries the wide nibble, so the L files get a code of
// their own (0xC) and the M files 0x8.  The source field names only the
// base and L files; an M-file or D-file source has no encoding in any
// operand combination.

#include "vabsb.h"
#include "asm_common.h"
#include "c7x_encoder.h"

static uint32_t
vabsb_src_hi(thames_reg r)
{
   uint32_t group = c7x_bank_hi_group(r);
   if (group == C7X_BANK_HI_INVALID)
      return C7X_BANK_HI_INVALID;
   if (c7x_bank_is_long(r.bank))
      return 0x8u | group;
   if (c7x_bank_is_base(r.bank))
      return group;
   return C7X_BANK_HI_INVALID;
}

static uint32_t
vabsb_encode(uint32_t unit_code, thames_reg src, thames_reg dst, uint32_t is_half, uint32_t packet_continue)
{
   uint32_t src_hi = vabsb_src_hi(src);
   uint32_t dst_hi = c7x_bank_hi_wide(dst);
   if (unit_code == 0xffu || src_hi == C7X_BANK_HI_INVALID || dst_hi == C7X_BANK_HI_INVALID)
      return THAMES_ENCODING_FAIL_WORD();

   return c7x_encode_vabsb((c7x_vabsb_fields){
      .dst_hi = dst_hi,
      .dst_lo = dst.num & 3u,
      .src_hi = src_hi,
      .src_lo = src.num & 3u,
      .is_half = is_half,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

static uint32_t
vabsb_unit_code(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
      return 0u;
   case THAMES_UNIT_L2:
      return 1u;
   case THAMES_UNIT_S1:
      return 2u;
   case THAMES_UNIT_S2:
      return 3u;
   default:
      return 0xffu;
   }
}

thames_encoded
asm_VABSB(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   return (thames_encoded){vabsb_encode(vabsb_unit_code(unit), src, dst, 0u, packet_continue), 0, 0};
}

thames_encoded
asm_VABSH(thames_unit unit, thames_reg src, thames_reg dst, uint32_t packet_continue)
{
   return (thames_encoded){vabsb_encode(vabsb_unit_code(unit), src, dst, 1u, packet_continue), 0, 0};
}
