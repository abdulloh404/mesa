/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/sldd.py.

#include "sldd.h"
#include "c7x_encoder.h"

static uint32_t
sldd_dst_base(uint32_t bank)
{
   switch (bank) {
   case BANK_A:
      return 0x00u;
   case BANK_B:
      return 0x40u;
   case BANK_D:
      return 0x80u;
   case BANK_AL:
      return 0xC0u;
   case BANK_BL:
      return 0xD0u;
   case BANK_AM:
      return 0xE0u;
   case BANK_BM:
      return 0xF0u;
   default:
      return 0xFFFFFFFFu;
   }
}

thames_encoded
asm_SLDD(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   /* SLDD is D1/D2, base D15 or PC. */
   uint32_t unit_code, op_base;
   if (unit == THAMES_UNIT_D1) {
      unit_code = 6u;
      op_base = 0x816u;
   } else if (unit == THAMES_UNIT_D2) {
      unit_code = 2u;
      op_base = 0x817u;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t base_val;
   if (base_bank == BANK_D && base_num == 15u)
      base_val = 0xFu;
   else if (base_bank == BANK_PC)
      base_val = 0x7u;
   else
      return THAMES_ENCODING_FAIL();

   /* Offset must be 8-byte aligned. */
   if (offset % 8u != 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t dst_b = sldd_dst_base(dst_bank);
   if (dst_b == 0xFFFFFFFFu)
      return THAMES_ENCODING_FAIL();

   uint32_t off_div = offset / 8u;
   uint32_t off_field, off_bit4, off_bit5;

   if (off_div < 0x20u) {
      off_field = off_div & 0xFu;
      off_bit4 = (off_div >> 4) & 0x1u;
      off_bit5 = 0u;
   } else {
      off_field = ((off_div & 0x1u) << 3);
      off_bit4 = (off_div >> 1) & 0x1u;
      off_bit5 = 1u;
   }

   uint32_t dst_field = dst_b + (dst_num * 4u) + (off_bit4 & 0x1u);

   /* pred_code=3 (unconditional) */
   uint32_t opcode = op_base + (3u << 6) + ((off_bit5 & 0x1u) << 8) + 0x8u;

   uint32_t word = c7x_encode_sldd((c7x_sldd_fields){
      .opcode = opcode,
      .dst = dst_field,
      .offset = off_field,
      .base = base_val,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   if (off_div >= 0x20u)
      return thames_make_cstx(word, unit, offset >> 5);
   return (thames_encoded){word, 0, 0};
}
