/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// LDD encoder.

#include "ldd.h"
#include "c7x_encoder.h"

/*
 * DST field (8 bits) — XOR-based bank encoding:
 *   bit 0 = off_hi_bit   (offset[4] for small, (off_div>>1)&1 for large)
 *   bit 1 = 0
 *   bit 2 = num[0]
 *   bit 3 = num[1]
 *   bit 4 = num[2] ^ is_BL ^ is_BM
 *   bit 5 = num[3] ^ is_AM ^ is_BM
 *   bit 6 = 1 ^ is_A
 *   bit 7 = 1 ^ is_A ^ is_B
 *
 * BASE field (4 bits):
 *   base_num[1..3] | (is_D_base << 3)
 *
 * OPCODE field (12 bits):
 *   op_base | (pred_code << 6) | (large_flag << 8) | (base_num[0] << 11)
 *   op_base: 0x16 for D1, 0x17 for D2
 *
 * UNIT field (3 bits): 6 for D1, 2 for D2
 */

thames_encoded
asm_LDD(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t offset, uint32_t predicated, thames_pred pred,
        uint32_t packet_continue)
{
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   /* Only A, D and PC base banks are valid */
   uint32_t is_D_base = (base_bank == BANK_D);
   uint32_t is_PC_base = (base_bank == BANK_PC);
   if (base_bank != BANK_A && !is_D_base && !is_PC_base)
      return THAMES_ENCODING_FAIL();
   /* PC encodes as base_num=15 (A-bank side) */
   if (is_PC_base)
      base_num = 15u;

   /* base_field carries base_num>>1 in three bits with the D-bank flag at
    * bit 3; a base_num above 15 overruns the index and collides with that
    * flag, naming a different base register. */
   if (base_num > 15u)
      return THAMES_ENCODING_FAIL();

   /* Offset must be 8-byte aligned (except PC-relative and D-bank, which use byte offsets) */
   if (!is_PC_base && !is_D_base && (offset & 7u) != 0u)
      return THAMES_ENCODING_FAIL();

   /* Compute offset sub-fields */
   uint32_t off_field, off_hi_bit, large_flag;
   if (is_PC_base || (is_D_base && (offset & 7u) != 0u)) {
      /* PC-relative and non-octet-aligned D-bank: always large mode, raw byte offset.
       * low 5 bits of byte offset → off_field[3:0] + off_hi_bit.
       * CSTX carries offset >> 5. */
      off_field = offset & 0xFu;
      off_hi_bit = (offset >> 4) & 1u;
      large_flag = 1u;
   } else {
      uint32_t off_div = offset / 8u;
      if (off_div < 32u) {
         /* Small offset: off_field = off_div[0..3], off_hi_bit = off_div[4] */
         off_field = off_div & 0xFu;
         off_hi_bit = (off_div >> 4) & 1u;
         large_flag = 0u;
      } else {
         /* Large offset: off_field = off_div[0] << 3, off_hi_bit = off_div[1] */
         off_field = (off_div & 1u) << 3;
         off_hi_bit = (off_div >> 1) & 1u;
         large_flag = 1u;
      }
   }

   /* DST field — XOR bank encoding */
   uint32_t is_A = (dst_bank == BANK_A);
   uint32_t is_B = (dst_bank == BANK_B);
   uint32_t is_D = (dst_bank == BANK_D);
   uint32_t is_AL = (dst_bank == BANK_AL);
   uint32_t is_BL = (dst_bank == BANK_BL);
   uint32_t is_AM = (dst_bank == BANK_AM);
   uint32_t is_BM = (dst_bank == BANK_BM);

   /* The XOR scheme's fall-through case is AL; a bank it does not name at all
    * (a vector or predicate file) takes that same case and aliases onto AL.
    * dst_num above 15 drops bit 4 and aliases mod 16. */
   if (!is_A && !is_B && !is_D && !is_AL && !is_BL && !is_AM && !is_BM)
      return THAMES_ENCODING_FAIL();
   if (dst_num > 15u)
      return THAMES_ENCODING_FAIL();

   uint32_t dst_field = (off_hi_bit) | ((dst_num & 1u) << 2) | (((dst_num >> 1) & 1u) << 3) |
                        ((((dst_num >> 2) & 1u) ^ is_BL ^ is_BM) << 4) |
                        ((((dst_num >> 3) & 1u) ^ is_AM ^ is_BM) << 5) | ((1u ^ is_A ^ is_D) << 6) |
                        ((1u ^ is_A ^ is_B) << 7);

   /* BASE field */
   uint32_t base_field = (base_num >> 1) | (is_D_base << 3);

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
         /* Can't encode instruction-level -> route to CCEXT0 */
         pred_code = 3u;
         ccext_nib = (uint8_t)(2u * (pred.num + 1u) + (pred.neg & 1u));
      }
   }

   /* Unit code and opcode base */
   uint32_t unit_code, op_base;
   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D1X) {
      unit_code = 6u;
      op_base = 0x16u;
   } else if (unit == THAMES_UNIT_D2 || unit == THAMES_UNIT_D2X) {
      unit_code = 2u;
      op_base = 0x17u;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t opcode = op_base | (pred_code << 6) | (large_flag << 8) | ((base_num & 1u) << 11);

   uint32_t word = c7x_encode_ldd((c7x_ldd_fields){
      .opcode = opcode,
      .dst = dst_field,
      .offset = off_field,
      .base = base_field,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   thames_encoded result;
   if (large_flag)
      result = thames_make_cstx(word, unit, offset >> 5);
   else
      result = (thames_encoded){word, 0, 0, 0};
   result.ccext_pred = ccext_nib;
   return result;
}

/* Register-indexed LDD: *base(reg) — A or D bank offset register */
thames_encoded
asm_LDD_R(thames_unit unit, thames_reg dst_r, thames_reg base_r, uint32_t dreg_packed, uint32_t predicated,
          thames_pred pred, uint32_t packet_continue)
{
   uint32_t off_reg_num = dreg_packed & 0xFu;
   uint32_t dreg_is_d = (dreg_packed >> 4) & 1u;
   uint32_t dst_bank = dst_r.bank, dst_num = dst_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   uint32_t is_D_base = (base_bank == BANK_D);
   if (base_bank != BANK_A && !is_D_base)
      return THAMES_ENCODING_FAIL();
   if (base_num > 15u)
      return THAMES_ENCODING_FAIL();

   /* DST field — same XOR bank encoding as immediate */
   uint32_t is_A = (dst_bank == BANK_A);
   uint32_t is_B = (dst_bank == BANK_B);
   uint32_t is_D = (dst_bank == BANK_D);
   uint32_t is_AL = (dst_bank == BANK_AL);
   uint32_t is_BL = (dst_bank == BANK_BL);
   uint32_t is_AM = (dst_bank == BANK_AM);
   uint32_t is_BM = (dst_bank == BANK_BM);

   if (!is_A && !is_B && !is_D && !is_AL && !is_BL && !is_AM && !is_BM)
      return THAMES_ENCODING_FAIL();
   if (dst_num > 15u)
      return THAMES_ENCODING_FAIL();

   uint32_t base_field = (base_num >> 1) | (is_D_base << 3);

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
         /* Can't encode instruction-level -> route to CCEXT0 */
         pred_code = 3u;
         ccext_nib = (uint8_t)(2u * (pred.num + 1u) + (pred.neg & 1u));
      }
   }

   uint32_t dst_field =
      dreg_is_d | /* bit 0: offset reg is D-bank */
      ((dst_num & 1u) << 2) | (((dst_num >> 1) & 1u) << 3) | ((((dst_num >> 2) & 1u) ^ is_BL ^ is_BM) << 4) |
      ((((dst_num >> 3) & 1u) ^ is_AM ^ is_BM) << 5) | ((1u ^ is_A ^ is_D) << 6) | ((1u ^ is_A ^ is_B) << 7);

   uint32_t unit_code, op_base;
   if (unit == THAMES_UNIT_D1 || unit == THAMES_UNIT_D1X) {
      unit_code = 6u;
      op_base = 0x16u;
   } else if (unit == THAMES_UNIT_D2 || unit == THAMES_UNIT_D2X) {
      unit_code = 2u;
      op_base = 0x17u;
   } else {
      return THAMES_ENCODING_FAIL();
   }

   uint32_t opcode = op_base | (pred_code << 6) | 0x200u /* register-indexed flag (bit 9) */
                     | ((base_num & 1u) << 11);

   uint32_t word = c7x_encode_ldd((c7x_ldd_fields){
      .opcode = opcode,
      .dst = dst_field,
      .offset = off_reg_num,
      .base = base_field,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   thames_encoded result = {word, 0, 0, 0};
   result.ccext_pred = ccext_nib;
   return result;
}
