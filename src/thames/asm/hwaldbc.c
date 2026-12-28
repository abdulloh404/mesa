/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWALDBC - Load B and C Matrices

#include "hwaldbc.h"
#include "c7x_encoder.h"

thames_encoded
asm_HWALDBC(thames_unit unit, uint32_t dst_vbl, uint32_t src_vbl, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L2)
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_hwaldbc((c7x_hwaldbc_fields){
                              .src_nibble = src_vbl & 0xFu,
                              .dst_nibble = ((dst_vbl * 4u) + 2u) & 0xFu,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

thames_encoded
asm_HWALDBC_VBL_SE(thames_unit unit, uint32_t dst_vbl, uint32_t se_idx, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L2)
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_hwaldbc_vbl_se((c7x_hwaldbc_vbl_se_fields){
                              .src_nibble = 0xEu | (se_idx & 1u),
                              .dst_nibble = ((dst_vbl * 4u) + 2u) & 0xFu,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

thames_encoded
asm_HWALDBC_SE_VBL(thames_unit unit, uint32_t se_idx, uint32_t src_vbl, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L2)
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_hwaldbc_se_vbl((c7x_hwaldbc_se_vbl_fields){
                              .src_nibble = src_vbl & 0xFu,
                              .dst_nibble = (0xAu + (se_idx & 1u) * 4u) & 0xFu,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

thames_encoded
asm_HWALDBC_SE(thames_unit unit, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L2)
      return THAMES_ENCODING_FAIL();
   return (thames_encoded){c7x_encode_hwaldbc_se((c7x_hwaldbc_se_fields){
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
