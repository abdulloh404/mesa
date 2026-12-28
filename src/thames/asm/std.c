/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// STD encoder.

#include "std.h"
#include "c7x_encoder.h"
#include "store_common.h"

thames_encoded
asm_STD(thames_unit unit, thames_reg src_r, thames_reg base_r, uint64_t offset, uint32_t postinc, uint32_t predicated,
        uint32_t pred_reg, uint32_t pred_neg, uint32_t packet_continue)
{
   uint32_t src_bank = src_r.bank, src_num = src_r.num;
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   uint32_t unit_code = st_unit_code(unit);
   if (unit_code == 0xffffffffu)
      return THAMES_ENCODING_FAIL();

   if (!st_src_bank_allowed(unit, src_bank))
      return THAMES_ENCODING_FAIL();

   /* top4 carries src_num>>2 in two bits below the B/D bank flags; a
    * src_num above 15 sets bit 2, colliding with the B-bank flag. */
   if (src_num > 15u)
      return THAMES_ENCODING_FAIL();

   /* Accept A, D, and PC banks for base register.
    * PC-relative is encoded as A15 + large-offset path. */
   uint32_t is_PC = (base_bank == BANK_PC);
   if (is_PC) {
      base_bank = BANK_A;
      base_num = 15u;
   }
   if (base_bank != BANK_A && base_bank != BANK_D)
      return THAMES_ENCODING_FAIL();
   /* base high field is base_num>>1 with the D-bank flag at bit 3; base_num
    * above 15 overruns into that flag. */
   if (base_num > 15u)
      return THAMES_ENCODING_FAIL();

   /* top4: src register predicate — (num>>2) | bank_flag */
   uint32_t top4 = (src_num >> 2) | ((src_bank == BANK_B) << 2) | ((src_bank == BANK_D) << 3);

   /* Base register high bits: (num>>1) | is_D_bank<<3 */
   uint32_t base_hi = (base_num >> 1) | ((base_bank == BANK_D) << 3);

   /* low6: predicate condition in bits [5:4], opcode id in bits [3:0] */
   uint32_t low6 = 0x37u;
   uint8_t ccext_nib = 0;
   if (predicated) {
      if (pred_reg <= 1u && !(pred_reg == 1u && pred_neg)) {
         /* Instruction-level: A0/!A0/A1 (NOT !A1 — collides with unpredicated) */
         uint32_t pcode = ((pred_reg & 1u) << 1) | (pred_neg ? 1u : 0u);
         low6 = 0x07u | (pcode << 4);
      } else {
         /* Can't encode instruction-level -> route to CCEXT0 */
         low6 = 0x37u; /* non-predicated in the word */
         ccext_nib = (uint8_t)(2u * (pred_reg + 1u) + (pred_neg & 1u));
      }
   }

   uint32_t mid6, high6, opcode;
   int64_t off_s = (int64_t)offset >> 3;

   /* Determine whether to use the large-offset path.
    * PC-relative always uses large; postinc uses large when the
    * signed offset/8 doesn't fit in 5 bits unsigned.
    * Non-postinc needs large when offset > 248 (max 5-bit offset_scaled)
    * OR when offset is not a multiple of 8 (small path only encodes
    * exact multiples of 8 via the offset/8 field). */
   uint32_t is_large = is_PC || (postinc ? (off_s < 0 || off_s > 31) : (offset > 248u || (offset & 7u) != 0u));

   if (is_large) {
      /* Large offset: mid6 bit[2] flag, offset bits in opcode.
       * Postinc uses mid6 base 0x15, non-postinc uses 0x05. */
      mid6 = (postinc ? 0x15u : 0x05u) | ((base_num & 1u) << 5);
      high6 = base_hi;
      if (is_PC) {
         /* PC-relative: 3 bits of word-scaled offset (offset >> 2) & 7.
          * This encodes the low 3 bits where bit0 = not-8-aligned flag. */
         opcode = (((uint32_t)(offset >> 2)) & 7u) | ((src_num & 3u) << 4);
      } else {
         /* Encode bits[4:2] of offset into opcode bits[2:0].  The CSTX
          * carries bits[∞:5]; high6 carries base only (no offset bits). */
         opcode = ((offset >> 2u) & 7u) | ((src_num & 3u) << 4);
      }
   } else if (postinc) {
      /* Small post-increment: same layout as small non-postinc,
       * but mid6 base = 0x11 instead of 0x01. */
      mid6 = 0x11u | ((base_num & 1u) << 5);
      high6 = base_hi | (((offset >> 3) & 3u) << 4);
      opcode = (offset >> 5) | ((src_num & 3u) << 4);
   } else {
      /* Small non-postinc offset (0–248): 5-bit offset/8 field */
      mid6 = 1u | ((base_num & 1u) << 5);
      high6 = base_hi | (((offset >> 3) & 3u) << 4);
      opcode = (offset >> 5) | ((src_num & 3u) << 4);
   }

   uint32_t word = c7x_encode_std((c7x_std_fields){
      .unknown_top4 = top4,
      .opcode = opcode,
      .operand_low6 = low6,
      .operand_mid6 = mid6,
      .operand_high6 = high6,
      .unit = unit_code,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   thames_encoded result;
   if (is_large)
      result = thames_make_cstx(word, unit, (uint32_t)(offset >> 5));
   else
      result = (thames_encoded){word, 0, 0, 0};
   result.ccext_pred = ccext_nib;
   return result;
}