/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Supports D1/D2 units with D0, D1, D15 bases.

#include "slduw.h"
#include "c7x_encoder.h"

static uint32_t
slduw_dst_field(uint32_t bank, uint32_t num)
{
   switch (bank) {
   case BANK_A:
      return num * 4u;
   case BANK_B:
      return 0x40u + num * 4u;
   case BANK_D:
      return 0x80u + num * 4u;
   case BANK_AL:
      return 0xC0u + num;
   case BANK_BL:
      return 0xD0u + num;
   case BANK_AM:
      return 0xE0u + num;
   case BANK_BM:
      return 0xF0u + num;
   default:
      return 0xFFFFFFFFu;
   }
}

thames_encoded
asm_SLDUW(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   /* Unit: D1 or D2 */
   uint32_t unit_code, is_d2;
   if (unit == THAMES_UNIT_D1) {
      unit_code = 6u;
      is_d2 = 0u;
   } else if (unit == THAMES_UNIT_D2) {
      unit_code = 2u;
      is_d2 = 1u;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   /* Base must be D-bank */
   if (base_bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   uint32_t dst = slduw_dst_field(dst_bank, dst_num);
   if (dst == 0xFFFFFFFFu)
      return THAMES_ENCODING_FAIL();

   /* base field: (base_num >> 1) | 0x8 */
   uint32_t base_field = 0x8u | (base_num >> 1);

   /* opcode: 0xFC for D1, 0xFD for D2; bit 11 set for non-D0 bases */
   uint32_t opcode = 0xFCu + is_d2;
   if (base_num & 1u)
      opcode |= 0x800u;

   uint32_t off_field;
   uint32_t use_cstx = 0u;
   uint32_t cstx_val = 0u;

   if (offset % 4u == 0u && offset / 4u < 16u) {
      /* Compact form: word-aligned, fits in 4-bit field */
      off_field = offset / 4u;
   } else {
      /* CSTX-extended form: raw byte offset */
      off_field = offset & 0xFu;
      opcode |= 0x100u;
      cstx_val = offset >> 4;
      use_cstx = 1u;
   }

   uint32_t word = c7x_encode_slduw((c7x_slduw_fields){
      .opcode = opcode,
      .dst = dst,
      .offset = off_field,
      .base = base_field,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });

   if (use_cstx)
      return thames_make_cstx(word, unit, cstx_val);
   return (thames_encoded){word, 0, 0};
}
