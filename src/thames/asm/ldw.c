/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// LDW encoder.

#include "ldw.h"
#include "c7x_encoder.h"

/*
 * LDW bit layout (from XML):
 *   dest(8)[31:24] + offset(12)[23:12] + baseR(4)[11:8] + footer(7)[7:1] + pc(1)[0:0]
 *
 * Two encoding modes determined by off_div (offset / 4):
 *
 *   Small offset (off_div < 32): straight layout
 *     dest = off_bit4 | (dst_reg << 2) | (bank_enc << 6 or << 4)
 *     off12 = (off_lo4 << 8) | base_field
 *
 *   Large offset (off_div >= 32): CSTX prefix carries off_div >> 3
 *     LDW word encodes only off_div[2:0]:
 *       dest[0] = (off_div >> 2) & 1
 *       off12[11:10] = off_div[1:0]
 *       off12[0] = 1 (large-mode flag)
 *
 * base_field = (is_D_base << 7) | (base_num << 3)
 *
 * DST bank encoding in dest[7:6]:
 *   A=00, B=01, D=10, extended=11
 * For extended banks, dest[5:4] selects:
 *   AL=00, BL=01, AM=10, BM=11
 * and dest[3:2] = dst_num (2-bit, regs 0-3).
 */

thames_encoded
asm_LDW(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated, thames_pred pred,
        uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   /* Only A, D, and PC base banks are valid */
   uint32_t is_D_base = (base_bank == BANK_D);
   uint32_t is_PC_base = (base_bank == BANK_PC);
   if (base_bank != BANK_A && !is_D_base && !is_PC_base)
      return THAMES_ENCODING_FAIL();

   /* Offset must be 4-byte aligned */
   if ((offset & 3u) != 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t off_div = offset >> 2;

   /* Unit selection */
   uint32_t is_D1;
   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D1X)
      is_D1 = 1u;
   else if (unit == THAMES_UNIT_D2 || unit == THAMES_UNIT_D2X)
      is_D1 = 0u;
   else
      return THAMES_ENCODING_FAIL();

   /* DST bank encoding:
    * Basic banks (A,B,D): dest[7:6]=bank_hi, dest[5:2]=dst_num (4-bit)
    * Extended banks (AL,BL,AM,BM): dest[7:6]=11, dest[5:4]=bank_ext, dest[3:2]=dst_num (2-bit)
    */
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

   if (is_PC_base) {
      /* PC-relative: always uses large-offset format with base_num=15 */
      uint32_t pc_base_field = (0xFu << 3); /* base_num=15, is_D=0 */
      uint32_t dest_lsb = (off_div >> 2) & 1u;
      uint32_t off_lo2 = off_div & 3u;

      if (bank_hi < 3u)
         dest = dest_lsb | (dst_num << 2) | (bank_hi << 6);
      else
         dest = dest_lsb | (dst_num << 2) | (bank_ext << 4) | (3u << 6);

      off12 = (off_lo2 << 10) | pc_base_field | 1u;
   } else if (off_div < 32u) {
      /* Small offset mode */
      uint32_t off_lo4 = off_div & 0xFu;
      uint32_t off_bit4 = (off_div >> 4) & 1u;

      if (bank_hi < 3u)
         dest = off_bit4 | (dst_num << 2) | (bank_hi << 6);
      else
         dest = off_bit4 | (dst_num << 2) | (bank_ext << 4) | (3u << 6);

      off12 = (off_lo4 << 8) | base_field;
   } else {
      /* Large offset mode — CSTX prefix carries off_div >> 3 */
      uint32_t dest_lsb = (off_div >> 2) & 1u;
      uint32_t off_lo2 = off_div & 3u;

      if (bank_hi < 3u)
         dest = dest_lsb | (dst_num << 2) | (bank_hi << 6);
      else
         dest = dest_lsb | (dst_num << 2) | (bank_ext << 4) | (3u << 6);

      off12 = (off_lo2 << 10) | base_field | 1u;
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

   uint32_t cstx = is_PC_base || (off_div >= 32u);

   uint32_t baseR = (pred_code << 2) | 0x1u;
   uint32_t footer = is_D1 ? 0x26u : 0x2Au;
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
asm_LDW_R(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t dreg_packed, uint32_t predicated,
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

   /* DST bank encoding — same as immediate mode, but LSB = 0 (no off_bit4) */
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
   if (bank_hi < 3u)
      dest = dreg_is_d | (dst_num << 2) | (bank_hi << 6);
   else
      dest = dreg_is_d | (dst_num << 2) | (bank_ext << 4) | (3u << 6);

   uint32_t base_field = (is_D_base << 7) | (base_num << 3);
   uint32_t off12 = ((off_reg_num & 0xFu) << 8) | base_field | 0x02u;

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

   uint32_t baseR = (pred_code << 2) | 0x1u;
   uint32_t footer = is_D1 ? 0x26u : 0x2Au;

   uint32_t word = c7x_encode_ldw((c7x_ldw_fields){
      .dest = dest,
      .offset = off12,
      .baseR = baseR,
      .footer = footer,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   thames_encoded result = {word, 0, 0, 0};
   result.ccext_pred = ccext_nib;
   return result;
}
