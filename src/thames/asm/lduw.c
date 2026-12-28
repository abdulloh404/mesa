/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "lduw.h"
#include "c7x_encoder.h"
#include "load_common.h"

thames_encoded
asm_LDUW(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated, thames_pred pred,
         uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   /* Accept A, D, and PC base banks.
    * PC-relative is encoded as A15 + large-offset path with byte offsets. */
   uint32_t is_PC = (base_bank == BANK_PC);
   if (is_PC) {
      base_bank = BANK_A;
      base_num = 15u;
   }

   /* base_field takes base_num>>1 in three bits plus the D-bank flag; an
    * unnamed bank falls through as A and a base_num above 15 overruns the
    * index into that flag, either way naming a different base register. */
   if (base_bank != BANK_A && base_bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   if (base_num > 15u)
      return THAMES_ENCODING_FAIL();

   uint32_t unit_code, side_bit;
   switch (unit) {
   case THAMES_UNIT_D1:
   case THAMES_UNIT_D1X:
      unit_code = 6u;
      side_bit = 0u;
      break;
   case THAMES_UNIT_D2:
      unit_code = 2u;
      side_bit = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t dst = ld_dst_field(dst_bank, dst_num);
   if (dst == 0xFFFFFFFFu)
      return THAMES_ENCODING_FAIL();

   uint32_t is_d = (base_bank == BANK_D) ? 1u : 0u;
   uint32_t base_field = ((base_num >> 1) & 0x7u) | (is_d << 3);
   uint32_t offset_field;
   uint32_t large_mode;

   if (is_PC) {
      /* PC-relative: always large mode, raw byte offset encoding.
       * offset_field[3:0] = byte_offset[3:0], dst bit 0 = byte_offset[4].
       * CSTX carries byte_offset >> 5. */
      offset_field = offset & 0xFu;
      dst |= ((offset >> 4) & 1u);
      large_mode = 1u;
   } else {
      uint32_t word_offset = offset >> 2;
      if (word_offset > 0x1fu) {
         /* Large offset: lower bits shift up, high bit into dst bit 0 */
         offset_field = (word_offset & 3u) << 2;
         dst |= ((word_offset >> 2) & 1u);
         large_mode = 1u;
      } else {
         /* Small offset: 5-bit split across offset_field and dst bit 0 */
         offset_field = word_offset & 0xfu;
         dst |= ((word_offset >> 4) & 1u);
         large_mode = 0u;
      }
   }

   /* Predicate code: non-pred=3, [A0]=0, [!A0]=1, [A1]=2 */
   uint32_t pred_code;
   uint8_t ccext_nib = 0;
   if (!predicated) {
      pred_code = 3u;
   } else {
      if (pred.bank != BANK_A)
         return THAMES_ENCODING_FAIL();
      if (pred.num == 0u && !pred.neg)
         pred_code = 0u;
      else if (pred.num == 0u && pred.neg)
         pred_code = 1u;
      else if (pred.num == 1u && !pred.neg)
         pred_code = 2u;
      else {
         pred_code = 3u;
         ccext_nib = (uint8_t)(2u * (pred.num + 1u) + (pred.neg & 1u));
      }
   }

   uint32_t mode_field = (pred_code << 2) | 0x03u /* unsigned(1) | 1 */
                         | ((base_num & 1u) << 7) | (large_mode ? 0x10u : 0u);

   uint32_t result = c7x_encode_lduw((c7x_lduw_fields){
      .dst = dst,
      .offset = offset_field,
      .base = base_field,
      .mode = mode_field,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });

   result |= (side_bit << 4);
   thames_encoded enc_result;
   if (large_mode)
      enc_result = thames_make_cstx(result, unit, offset >> 5);
   else
      enc_result = (thames_encoded){result, 0, 0, 0};
   enc_result.ccext_pred = ccext_nib;
   return enc_result;
}

/* Register-indexed LDUW: *base[Rn] */
thames_encoded
asm_LDUW_R(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t dreg_packed, uint32_t predicated,
           thames_pred pred, uint32_t packet_continue)
{
   uint32_t dreg_num = dreg_packed & 0xFu;
   uint32_t dreg_is_d = (dreg_packed >> 4) & 1u;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   if (base_bank != BANK_A && base_bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   if (base_num > 15u)
      return THAMES_ENCODING_FAIL();

   uint32_t unit_code, side_bit;
   switch (unit) {
   case THAMES_UNIT_D1:
   case THAMES_UNIT_D1X:
      unit_code = 6u;
      side_bit = 0u;
      break;
   case THAMES_UNIT_D2:
   case THAMES_UNIT_D2X:
      unit_code = 2u;
      side_bit = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t dst = ld_dst_field(dst_bank, dst_num);
   if (dst == 0xFFFFFFFFu)
      return THAMES_ENCODING_FAIL();

   /* dest LSB = dreg_is_d (D-bank index register → 1, A-bank → 0) */
   dst |= dreg_is_d;

   uint32_t is_d = (base_bank == BANK_D) ? 1u : 0u;
   uint32_t base_field = ((base_num >> 1) & 0x7u) | (is_d << 3);

   /* Predicate code: non-pred=3, [A0]=0, [!A0]=1, [A1]=2 */
   uint32_t pred_code;
   uint8_t ccext_nib = 0;
   if (!predicated) {
      pred_code = 3u;
   } else {
      if (pred.bank != BANK_A)
         return THAMES_ENCODING_FAIL();
      if (pred.num == 0u && !pred.neg)
         pred_code = 0u;
      else if (pred.num == 0u && pred.neg)
         pred_code = 1u;
      else if (pred.num == 1u && !pred.neg)
         pred_code = 2u;
      else {
         pred_code = 3u;
         ccext_nib = (uint8_t)(2u * (pred.num + 1u) + (pred.neg & 1u));
      }
   }

   uint32_t mode_field = (pred_code << 2) | 0x03u          /* unsigned(1) | 1 */
                         | ((base_num & 1u) << 7) | 0x20u; /* register-indexed flag */

   uint32_t result = c7x_encode_lduw((c7x_lduw_fields){
      .dst = dst,
      .offset = dreg_num & 0xFu,
      .base = base_field,
      .mode = mode_field,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });

   result |= (side_bit << 4);
   thames_encoded enc_result = {result, 0, 0, 0};
   enc_result.ccext_pred = ccext_nib;
   return enc_result;
}

/* LDUW .D1 *base(SA1++),BLn — streaming-address load unsigned word.
 * Encoding: (dst_field<<26) | (0x01<<20) | (base_field<<14) | (0x2f<<8) | (0x13<<2) | (side<<1) | pc
 * dst_field = 0x34 + BLn (for BL0..BL7)
 * base_field = base_num*2+1 (A-bank) or 0x20|(base_num*2+1) (D-bank)
 */
thames_encoded
asm_LDUW_SA1(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   uint32_t side;
   switch (unit) {
   case THAMES_UNIT_D1:
      side = 0u;
      break;
   case THAMES_UNIT_D2:
      side = 1u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   if (dst_bank != BANK_BL)
      return THAMES_ENCODING_FAIL();

   uint32_t dst_field = 0x34u + dst_num;

   /* base_field is base_num*2+1 in six bits, with 0x20 marking the D bank; a
    * base_num above 15 pushes the A-bank value past 0x1f and aliases onto the
    * D-bank encoding of a lower register. */
   if (base_num > 15u)
      return THAMES_ENCODING_FAIL();

   uint32_t base_field;
   if (base_bank == BANK_A)
      base_field = base_num * 2u + 1u;
   else if (base_bank == BANK_D)
      base_field = 0x20u | (base_num * 2u + 1u);
   else
      return THAMES_ENCODING_FAIL();

   uint32_t word = (dst_field << 26) | (0x01u << 20) | (base_field << 14) | (0x2fu << 8) | (0x13u << 2) | (side << 1) |
                   (packet_continue ? 1u : 0u);
   return (thames_encoded){word, 0, 0, 0};
}
