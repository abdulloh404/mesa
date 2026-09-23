/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "maskh.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── P-unit PSA form: MASKH .P2 PSAn, Pdst ──────────────────── */

thames_encoded
asm_MASKH_PSA(uint32_t psa_idx, uint32_t pdst, uint32_t packet_continue)
{
   return (thames_encoded){
      c7x_encode_maskh_psa(
         (c7x_maskh_psa_fields){.pdst = pdst & 7u, .psa_idx = psa_idx & 0x3Fu, .packet_continue = packet_continue}),
      0, 0};
}
