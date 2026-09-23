/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/vshrw.py.

#include "vshrw.h"
#include "c7x_encoder.h"
#include "vshlw.h"

static const uint32_t UNIT_CODE_L1 = 0u;
static const uint32_t UNIT_CODE_L2 = 1u;
static const uint32_t UNIT_CODE_S1 = 2u;
static const uint32_t UNIT_CODE_S2 = 3u;

static uint32_t
unit_to_code(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L1X:
      return UNIT_CODE_L1;
   case THAMES_UNIT_L2:
   case THAMES_UNIT_L2X:
      return UNIT_CODE_L2;
   case THAMES_UNIT_S1:
      return UNIT_CODE_S1;
   case THAMES_UNIT_S2:
   case THAMES_UNIT_S2X:
      return UNIT_CODE_S2;
   default:
      return 0u;
   }
}

#define VSHRW_FIELD_INVALID 0xFFFFFFFFu

static uint32_t
dst_field(thames_reg dst)
{
   switch (dst.bank) {
   case BANK_AL:
   case BANK_BL:
   case BANK_VBL:
      /* 48+num overruns the 6-bit field past num 15. */
      if (dst.num > 15u)
         return VSHRW_FIELD_INVALID;
      return 48u + dst.num;
   case BANK_AM:
   case BANK_BM:
   case BANK_VBM:
      return 32u + dst.num;
   case BANK_D:
      return 16u + dst.num;
   case BANK_A:
   case BANK_B:
   case BANK_VB:
      return dst.num;
   default:
      /* Any other bank is not a destination this shift can name. */
      return VSHRW_FIELD_INVALID;
   }
}

static uint32_t
src_field(thames_unit unit, thames_reg src)
{
   uint32_t base = src.num;
   switch (unit) {
   case THAMES_UNIT_L1X:
   case THAMES_UNIT_L2X:
   case THAMES_UNIT_S2X:
      /* The cross path adds 16; a num above 15 then overruns the 5-bit
       * field and aliases a low register. */
      if (src.num > 15u)
         return VSHRW_FIELD_INVALID;
      base += 16u;
      break;
   default:
      break;
   }
   return base;
}

thames_encoded
asm_VSHRW(thames_unit unit, thames_reg src, uint32_t imm, thames_reg dst, uint32_t packet_continue)
{
   uint32_t src_long = (src.bank == BANK_AL || src.bank == BANK_BL) ? 1u : 0u;

   uint32_t src1 = src_field(unit, src);
   uint32_t dst_f = dst_field(dst);
   if (src1 == VSHRW_FIELD_INVALID || dst_f == VSHRW_FIELD_INVALID)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vshrw((c7x_vshrw_fields){
                              .imm = imm & 0x3Fu,
                              .src1 = src1,
                              .src_long = src_long,
                              .dst = dst_f,
                              .unit = unit_to_code(unit),
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

/* 3-register VSHRW: same layout as VSHLW with bits[9:8] = 0b11 (OR 0x300).
 * Reuses asm_VSHLW / asm_VSHLW_SCALAR implementations.                     */

thames_encoded
asm_VSHRW_VEC(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t packet_continue)
{
   /* Vector form for L1/L2, scalar form for everything else */
   thames_encoded r;
   if (unit == THAMES_UNIT_L1 || unit == THAMES_UNIT_L2)
      r = asm_VSHLW(unit, src, shift, dst, packet_continue);
   else
      r = asm_VSHLW_SCALAR(unit, src, shift, dst, packet_continue);
   r.word |= 0x300u;
   return r;
}

thames_encoded
asm_VSHRW_SCALAR(thames_unit unit, thames_reg src, thames_reg shift, thames_reg dst, uint32_t packet_continue)
{
   thames_encoded r = asm_VSHLW_SCALAR(unit, src, shift, dst, packet_continue);
   r.word |= 0x300u;
   return r;
}
