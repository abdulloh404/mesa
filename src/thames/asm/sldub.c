/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// SLDUB — scalar load unsigned byte with post-increment.  The SLD family's
// byte form: the destination-bank map, base field and CSTX spill are
// SLDUW's, but the element size is 1, so the offset is the byte count itself
// (a five-bit field whose top bit rides bit24) and the opcode constant is
// the byte one.

#include "sldub.h"
#include <stdbool.h>

#include "c7x_encoder.h"

/* The byte form places the destination number at the same bits[29:26] for
 * every bank (number << 2 above the bank code), unlike SLDUW's map, which
 * packs the long and mid files' number one bit lower. */
static uint32_t
sldub_dst_field(uint32_t bank, uint32_t num)
{
   /* Four bits carry number << 2 above the bank code, so the long and mid
    * files, whose codes sit 0x10 apart, hold numbers 0 to 3 only; a
    * larger number would land in the next bank's code. */
   const bool wide = bank == BANK_A || bank == BANK_B || bank == BANK_D;
   if (num >= (wide ? 16u : 4u))
      return 0xFFFFFFFFu;

   switch (bank) {
   case BANK_A:
      return num * 4u;
   case BANK_B:
      return 0x40u + num * 4u;
   case BANK_D:
      return 0x80u + num * 4u;
   case BANK_AL:
      return 0xC0u + num * 4u;
   case BANK_BL:
      return 0xD0u + num * 4u;
   case BANK_AM:
      return 0xE0u + num * 4u;
   case BANK_BM:
      return 0xF0u + num * 4u;
   default:
      return 0xFFFFFFFFu;
   }
}

thames_encoded
asm_SLDUB(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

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

   if (base_bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   uint32_t dst = sldub_dst_field(dst_bank, dst_num);
   if (dst == 0xFFFFFFFFu)
      return THAMES_ENCODING_FAIL();

   uint32_t base_field = 0x8u | (base_num >> 1);

   uint32_t opcode = 0x4F8u + is_d2;
   if (base_num & 1u)
      opcode |= 0x800u;

   /* The offset is a byte count.  Its low five bits sit in the word — four
    * in the offset field, the fifth folded onto the destination field's low
    * bit (bit24) — and anything above five bits spills to a CSTX constant,
    * the same mechanism SLDUW uses for its word offset. */
   uint32_t off_low5 = offset & 0x1Fu;
   uint32_t off_field = off_low5 & 0xFu;
   uint32_t off_bit4 = (off_low5 >> 4) & 1u;
   dst |= off_bit4;

   uint32_t use_cstx = 0u;
   uint32_t cstx_val = 0u;
   if (offset >= 0x20u) {
      opcode |= 0x100u;
      cstx_val = offset >> 5;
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
