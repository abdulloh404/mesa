/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "ldub.h"
#include "c7x_encoder.h"
#include "load_common.h"

thames_encoded
asm_LDUB(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated, thames_pred pred,
         uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   uint32_t unit_code, form;

   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D1X) {
      unit_code = 6u;
      form = 0u;
   } else if (unit == THAMES_UNIT_D2 || unit == THAMES_UNIT_D2X) {
      unit_code = 2u;
      form = 1u;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t dst = ld_dst_field(dst_bank, dst_num);
   if (dst == 0xFFFFFFFFu)
      return THAMES_ENCODING_FAIL();
   /* Carry offset[4] in dst LSB. */
   dst |= ((offset >> 4) & 1u);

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

   uint32_t mode_field = (pred_code << 2) | 0x03u /* unsigned(1) | 1 */
                         | ((base_num & 1u) << 7) | ((offset > 0x1fu) ? 0x10u : 0u);
   uint32_t offset_field = offset & 0xfu;

   uint32_t word = c7x_encode_ldub((c7x_ldub_fields){
      .dst = dst,
      .offset = offset_field,
      .base = base_field,
      .mode = mode_field,
      .unit = unit_code,
      .form = form,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   thames_encoded result;
   if (offset > 0x1fu)
      result = thames_make_cstx(word, unit, offset >> 5);
   else
      result = (thames_encoded){word, 0, 0, 0};
   result.ccext_pred = ccext_nib;
   return result;
}

/* Post-increment form: same as LDUB but sets bit 6 of mode (0x40). */
thames_encoded
asm_LDUB_POST(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated,
              thames_pred pred, uint32_t packet_continue)
{
   thames_encoded r = asm_LDUB(unit, dst_r, base_r, offset, predicated, pred, packet_continue);
   /* Set the post-increment bit (bit 6 of mode = bit 14 of word). */
   r.word |= (1u << 14);
   return r;
}

/* D-register indexed LDUB: *base(Dn) */
thames_encoded
asm_LDUB_R(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t dreg_packed, uint32_t predicated,
           thames_pred pred, uint32_t packet_continue)
{
   uint32_t dreg_num = dreg_packed & 0xFu;
   uint32_t dreg_is_d = (dreg_packed >> 4) & 1u;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   uint32_t unit_code, form;
   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D1X) {
      unit_code = 6u;
      form = 0u;
   } else if (unit == THAMES_UNIT_D2 || unit == THAMES_UNIT_D2X) {
      unit_code = 2u;
      form = 1u;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t dst = ld_dst_field(dst_bank, dst_num);
   if (dst == 0xFFFFFFFFu)
      return THAMES_ENCODING_FAIL();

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

   /* D-register indexed: dest LSB = dreg_is_d (D-bank dreg → 1, A-bank → 0) */
   dst |= dreg_is_d;

   uint32_t mode_field = (pred_code << 2) | 0x03u          /* 0x03 = unsigned(1) | 1 */
                         | ((base_num & 1u) << 7) | 0x20u; /* register-indexed flag */

   uint32_t word = c7x_encode_ldub((c7x_ldub_fields){
      .dst = dst,
      .offset = dreg_num & 0xFu,
      .base = base_field,
      .mode = mode_field,
      .unit = unit_code,
      .form = form,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   thames_encoded result = {word, 0, 0, 0};
   result.ccext_pred = ccext_nib;
   return result;
}