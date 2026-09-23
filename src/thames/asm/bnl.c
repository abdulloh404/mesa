/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "bnl.h"
#include "c7x_encoder.h"

thames_encoded
asm_BNL(uint32_t target_word_index, uint32_t packet_continue)
{
   return (thames_encoded){c7x_encode_bnl((c7x_bnl_fields){.target_word_index = target_word_index & 0xFu,
                                                           .packet_continue = packet_continue}),
                           0};
}
