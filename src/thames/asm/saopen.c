/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/saopen.py.

#include "saopen.h"
#include "c7x_encoder.h"

thames_encoded
asm_SAOPEN(thames_reg cucr_pair, uint32_t sa_index, uint32_t packet_continue)
{
   /* Map CUCR pair pseudo-register num to SAOPEN cucr_pair field.
    * CUCR3:CUCR2 (0x11) → 1, CUCR5:CUCR4 (0x21) → 2, CUCR7:CUCR6 (0x32) → 3 */
   static const uint32_t saopen_cucr_map[] = {
      [0x11] = 1,
      [0x12] = 0,
      [0x21] = 2,
      [0x32] = 3,
   };
   uint32_t pair_code = saopen_cucr_map[cucr_pair.num & 0x3F];

   return (thames_encoded){c7x_encode_saopen((c7x_saopen_fields){
                              .sa_index = sa_index,
                              .cucr_pair = pair_code,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

thames_encoded
asm_SAOPEN_VBM0(uint32_t sa_index, uint32_t packet_continue)
{
   /* VBM0 form: opcode = 0x0008300e, sa_index at bits[21:20]. */
   uint32_t v = 0x0008300eu | ((sa_index & 0x3u) << 20) | (packet_continue & 1u);
   return (thames_encoded){v, 0};
}
