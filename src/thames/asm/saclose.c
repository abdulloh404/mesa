/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "saclose.h"
#include "c7x_encoder.h"

thames_encoded
asm_SACLOSE(uint32_t sa_index, uint32_t packet_continue)
{
   /* sa_index is 0-3; c7x_encode_saclose only has 1 bit at bit 21
    * for the upper bit.  The lower bit goes at bit 20 manually. */
   uint32_t result = c7x_encode_saclose((c7x_saclose_fields){
      .sa_index = (sa_index >> 1) & 1u,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   if (sa_index & 1u)
      result |= (1u << 20);
   return (thames_encoded){result, 0};
}
