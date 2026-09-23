/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula-based LDH / LDUH encoder.
// Reuses the LDW bit layout (dest(8) + offset(12) + baseR(4) + footer(7) + pc(1))
// with different footer values and halfword offset granularity.

#include "ldh.h"
#include "c7x_encoder.h"

/*
 * LDH / LDUH bit layout (same as LDW):
 *   dest(8)[31:24] + offset(12)[23:12] + baseR(4)[11:8] + footer(7)[7:1] + pc(1)[0:0]
 *
 * Differences from LDW:
 *   - footer: D1=0x16, D2=0x1A (vs LDW's 0x26/0x2A)
 *   - baseR: (pred_code << 2) | (unsigned << 1) | 1
 *     unsigned=0 for LDH, 1 for LDUH
 *   - offset alignment: 2-byte (halfword), off_div = offset >> 1
 *   - Large mode encodes 4 bits of off_div in word (vs LDW's 3 bits):
 *       dest[0] = off_div[3], off12[11:9] = off_div[2:0]
 *     CSTX = offset >> 5 (same as LDW)
 */

static thames_encoded
asm_ldh_common(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated,
               thames_pred pred, uint32_t is_unsigned, uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   /* Only A, D base banks (no PC-relative for now) */
   uint32_t is_D_base = (base_bank == BANK_D);
   if (base_bank != BANK_A && !is_D_base)
      return THAMES_ENCODING_FAIL();

   /* Offset must be 2-byte aligned */
   if ((offset & 1u) != 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t off_div = offset >> 1;

   /* Unit selection */
   uint32_t is_D1;
   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D1X)
      is_D1 = 1u;
   else if (unit == THAMES_UNIT_D2 || unit == THAMES_UNIT_D2X)
      is_D1 = 0u;
   else
      return THAMES_ENCODING_FAIL();

   /* DST bank encoding (same as LDW) */
   uint32_t bank_hi, bank_ext = 0u;
   switch (dst_bank) {
   case BANK_A:
      bank_hi = 0u;
      break;
   case BANK_B:
      bank_hi = 1u;
      break;
   case BANK_D:
      bank_hi = 2u;
      break;
   case BANK_AL:
      bank_hi = 3u;
      bank_ext = 0u;
      break;
   case BANK_BL:
      bank_hi = 3u;
      bank_ext = 1u;
      break;
   case BANK_AM:
      bank_hi = 3u;
      bank_ext = 2u;
      break;
   case BANK_BM:
      bank_hi = 3u;
      bank_ext = 3u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t dest, off12;
   uint32_t base_field = (is_D_base << 7) | (base_num << 3);

   if (off_div < 32u) {
      /* Small offset mode: 5-bit off_div in dest[0] + off12[11:8] */
      uint32_t off_lo4 = off_div & 0xFu;
      uint32_t off_bit4 = (off_div >> 4) & 1u;

      if (bank_hi < 3u)
         dest = off_bit4 | (dst_num << 2) | (bank_hi << 6);
      else
         dest = off_bit4 | (dst_num << 2) | (bank_ext << 4) | (3u << 6);

      off12 = (off_lo4 << 8) | base_field;
   } else {
      /* Large offset mode — CSTX prefix carries offset >> 5.
       * Word encodes off_div[3:0]:
       *   dest[0]     = (off_div >> 3) & 1
       *   off12[11:9] = off_div & 7
       *   off12[0]    = 1 (large-mode flag)
       */
      uint32_t dest_lsb = (off_div >> 3) & 1u;
      uint32_t off_lo3 = off_div & 7u;

      if (bank_hi < 3u)
         dest = dest_lsb | (dst_num << 2) | (bank_hi << 6);
      else
         dest = dest_lsb | (dst_num << 2) | (bank_ext << 4) | (3u << 6);

      off12 = (off_lo3 << 9) | base_field | 1u;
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

   uint32_t cstx = (off_div >= 32u);

   uint32_t baseR = (pred_code << 2) | (is_unsigned << 1) | 0x1u;
   uint32_t footer = is_D1 ? 0x16u : 0x1Au;
   uint32_t pc = packet_continue ? 1u : 0u;

   uint32_t word = c7x_encode_ldw((c7x_ldw_fields){
      .dest = dest,
      .offset = off12,
      .baseR = baseR,
      .footer = footer,
      .packet_continue = pc,
   });
   thames_encoded result;
   if (cstx)
      result = thames_make_cstx(word, unit, offset >> 5);
   else
      result = (thames_encoded){word, 0, 0, 0};
   result.ccext_pred = ccext_nib;
   return result;
}

thames_encoded
asm_LDH(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated, thames_pred pred,
        uint32_t packet_continue)
{
   return asm_ldh_common(unit, dst_r, base_r, offset, predicated, pred, 0u /* signed */, packet_continue);
}

thames_encoded
asm_LDUH(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated, thames_pred pred,
         uint32_t packet_continue)
{
   return asm_ldh_common(unit, dst_r, base_r, offset, predicated, pred, 1u /* unsigned */, packet_continue);
}

/* Register-indexed LDH: *base(reg) — A or D bank offset register */
thames_encoded
asm_LDH_R(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t dreg_packed, uint32_t predicated,
          thames_pred pred, uint32_t packet_continue)
{
   uint32_t off_reg_num = dreg_packed & 0xFu;
   uint32_t dreg_is_d = (dreg_packed >> 4) & 1u;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   uint32_t is_D_base = (base_bank == BANK_D);
   if (base_bank != BANK_A && !is_D_base)
      return THAMES_ENCODING_FAIL();

   uint32_t is_D1;
   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D1X)
      is_D1 = 1u;
   else if (unit == THAMES_UNIT_D2 || unit == THAMES_UNIT_D2X)
      is_D1 = 0u;
   else
      return THAMES_ENCODING_FAIL();

   uint32_t bank_hi, bank_ext = 0u;
   switch (dst_bank) {
   case BANK_A:
      bank_hi = 0u;
      break;
   case BANK_B:
      bank_hi = 1u;
      break;
   case BANK_D:
      bank_hi = 2u;
      break;
   case BANK_AL:
      bank_hi = 3u;
      bank_ext = 0u;
      break;
   case BANK_BL:
      bank_hi = 3u;
      bank_ext = 1u;
      break;
   case BANK_AM:
      bank_hi = 3u;
      bank_ext = 2u;
      break;
   case BANK_BM:
      bank_hi = 3u;
      bank_ext = 3u;
      break;
   default:
      return THAMES_ENCODING_FAIL();
   }

   uint32_t dest;
   uint32_t base_field = (is_D_base << 7) | (base_num << 3);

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

   /* dest LSB = dreg_is_d (1 when offset reg is D-bank, 0 for A-bank) */
   if (bank_hi < 3u)
      dest = dreg_is_d | (dst_num << 2) | (bank_hi << 6);
   else
      dest = dreg_is_d | (dst_num << 2) | (bank_ext << 4) | (3u << 6);

   /* off12 = (off_reg_num << 8) | base_field | 0x02 */
   uint32_t off12 = ((off_reg_num & 0xFu) << 8) | base_field | 0x02u;

   uint32_t baseR = (pred_code << 2) | 0x1u;
   uint32_t footer = is_D1 ? 0x16u : 0x1Au;
   uint32_t pc = packet_continue ? 1u : 0u;

   uint32_t word = c7x_encode_ldw((c7x_ldw_fields){
      .dest = dest,
      .offset = off12,
      .baseR = baseR,
      .footer = footer,
      .packet_continue = pc,
   });
   thames_encoded result = {word, 0, 0, 0};
   result.ccext_pred = ccext_nib;
   return result;
}
