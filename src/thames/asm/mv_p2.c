/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// MV .P2 — predicate register move (P-reg to P-reg).
// Layout: base 0x0080001a, src_preg at bits[16:14], dst_preg at bits[28:26].

#include "mv_p2.h"
#include "asm_common.h"
#include "c7x_encoder.h"

thames_encoded
asm_MV_P2(uint32_t src_preg, uint32_t dst_preg, uint32_t packet_continue)
{
   return (thames_encoded){c7x_encode_mv_p2((c7x_mv_p2_fields){.dst_preg = dst_preg & 0x7u,
                                                               .src_preg = src_preg & 0x7u,
                                                               .packet_continue = packet_continue}),
                           0, 0};
}
