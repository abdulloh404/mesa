/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Two forms: S-unit (register source) and P-unit (immediate source).

#include "maskb.h"
#include "asm_common.h"
#include "c7x_encoder.h"

/* ── S-unit form: MASKB .S2[X] src, Pdst ─────────────── */

thames_encoded
asm_MASKB_S(thames_unit unit, thames_reg src, uint32_t pdst, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_S2 && unit != THAMES_UNIT_S2X)
      return THAMES_ENCODING_FAIL();

   /* reg_num is a 4-bit field and only alu_is_long distinguishes the bank;
    * a bank outside A/AL/B/BL encodes as A, and src.num above 15 aliases
    * onto a lower register. */
   if (src.bank != BANK_A && src.bank != BANK_AL && src.bank != BANK_B && src.bank != BANK_BL)
      return THAMES_ENCODING_FAIL();
   if (src.num > 15u)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_maskb_s((c7x_maskb_s_fields){.pdst = pdst & 7u,
                                                                   .is_64 = alu_is_long(src.bank) ? 1u : 0u,
                                                                   .cross = (unit == THAMES_UNIT_S2X) ? 1u : 0u,
                                                                   .reg_num = src.num & 0xFu,
                                                                   .packet_continue = packet_continue}),
                           0, 0};
}

/* ── P-unit form: MASKB .P2 imm6, Pdst ──────────────── */

thames_encoded
asm_MASKB_P(uint32_t imm6, uint32_t pdst, uint32_t packet_continue)
{
   return (thames_encoded){
      c7x_encode_maskb_p(
         (c7x_maskb_p_fields){.pdst = pdst & 7u, .imm6 = imm6 & 0x3Fu, .packet_continue = packet_continue}),
      0, 0};
}

/* ── P-unit PSA form: MASKB .P2 PSAn, Pdst ──────────── */

thames_encoded
asm_MASKB_PSA(uint32_t psa_idx, uint32_t pdst, uint32_t packet_continue)
{
   return (thames_encoded){
      c7x_encode_maskb_psa(
         (c7x_maskb_psa_fields){.pdst = pdst & 7u, .psa_idx = psa_idx & 0x3Fu, .packet_continue = packet_continue}),
      0, 0};
}
