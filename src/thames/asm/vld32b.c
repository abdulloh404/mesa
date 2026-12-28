/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Fixed: base register encoding uses bits[19:15] = {is_d_bank, reg_num[3:0]},
// not the 3-bit base_code from XML.

#include "vld32b.h"
#include "c7x_encoder.h"

thames_encoded
asm_VLD32B(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   /* Accept A-bank, D-bank, or PC base registers */
   if (base.bank != BANK_A && base.bank != BANK_D && base.bank != BANK_PC)
      return THAMES_ENCODING_FAIL();

   /* VB, VBL, or VBM destination.  Only the first four of each local file are
    * reachable — 0x38 is AM0, not VBL4 — so a higher one has no encoding. */
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   /* PC-relative form: uses VLD4D-style vld4d_encode fields with constant 0x0000000c.
    * Always emits CSTX (val = offset >> 5; typically 0 for small offsets). */
   if (base.bank == BANK_PC) {
      uint32_t offset_code = 0x40u + (((offset >> 2u) & 0x7u) << 3u);
      uint32_t v = 0x0000000cu;
      v |= ((vb_field & 0x3fu) << 26);
      v |= ((offset_code & 0x7fu) << 19);
      v |= (7u << 16);   /* base_code = 7 for PC */
      v |= (0x95u << 8); /* base_mode = 0x95 for PC */
      v |= (packet_continue ? 1u : 0u);
      return thames_make_cstx(v, THAMES_UNIT_D1, offset >> 5u);
   }

   uint32_t is_d_bank = (base.bank == BANK_D) ? 1u : 0u;
   uint32_t base_num = base.num & 0xFu;
   uint32_t offset_bit3 = (offset >> 3u) & 0x1u;
   uint32_t offset_bit4 = (offset >> 4u) & 0x1u;

   /* Base constant 0x0200050c: bits always set (bit25, bit10, bit8, bit3, bit2).
    * Derived by taking the XML constant 0x0308950c and clearing bits
    * that belong to fields: bit24 (offset_bit4), bit19 (bank flag),
    * bit15 (reg LSB), bit12 (CSTX flag). */
   uint32_t v = 0x0200050cu;
   v |= ((vb_field & 0x3Fu) << 26);
   v |= (offset_bit3 << 23);
   v |= (is_d_bank << 19);
   v |= (base_num << 15);
   v |= (offset_bit4 << 24);
   v |= (packet_continue ? 1u : 0u);

   /* bit12 = 0 in standalone mode, 1 when CSTX extends the offset.
    * Native offset range (bits 3-4) covers offsets 0..24; offset >= 32
    * requires CSTX (cstx_const = offset >> 5). */
   if (offset < 0x20u) {
      return (thames_encoded){v, 0, 0};
   }
   v |= (1u << 12);
   return thames_make_cstx(v, THAMES_UNIT_D1, offset >> 5);
}

/* Post-increment form: VLD32B .D1 *reg++(offset),VBx
 * Both odd and even D-register bases are valid.
 * bit14=1 (PI flag).
 * bits[19:15] encode {is_d_bank, reg_num[3:0]} same as normal form.
 */
thames_encoded
asm_VLD32B_PI(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   /* This form encodes VB and VBL destinations only. */
   if (dst.bank == BANK_VBM)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   uint32_t is_d_bank = (base.bank == BANK_D) ? 1u : 0u;
   uint32_t base_num = base.num & 0xFu;
   uint32_t offset_bit3 = (offset >> 3u) & 0x1u;
   uint32_t offset_bit4 = (offset >> 4u) & 0x1u;

   /* Same base as normal but with bit14=1 (PI flag) */
   uint32_t v = 0x0200450cu; /* 0x0200050c | (1u << 14) */
   v |= ((vb_field & 0x3Fu) << 26);
   v |= (offset_bit3 << 23);
   v |= (is_d_bank << 19);
   v |= (base_num << 15);
   v |= (offset_bit4 << 24);
   v |= (packet_continue ? 1u : 0u);

   if (offset < 0x20u) {
      return (thames_encoded){v, 0, 0};
   }
   v |= (1u << 12);
   return thames_make_cstx(v, THAMES_UNIT_D1, offset >> 5);
}

thames_encoded
asm_VLD32B_SA(thames_reg base, uint32_t postinc, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   /* This form encodes VB and VBL destinations only. */
   if (dst.bank == BANK_VBM)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();
   uint32_t is_d_bank = (base.bank == BANK_D) ? 1u : 0u;

   uint32_t word = c7x_encode_vld32b_sa((c7x_vld32b_sa_fields){
      .vb_reg = vb_field,
      .base_code = base.num >> 1u,
      .base_lsb = base.num & 1u,
      .postinc = postinc,
      .packet_continue = packet_continue ? 1u : 0u,
   });
   word |= (is_d_bank << 19);
   return (thames_encoded){word, 0};
}

/* SA2 / SA2++ form: VLD32B .D1 *Rn(SA2[++]),VBx
 * Base constant differs from SA3 (0x0220250c vs 0x0230250c — bit20 cleared).
 * The sa2_mode field (bits[15:14]) = (base_num & 1) << 1 | postinc_bool. */
thames_encoded
asm_VLD32B_SA2(thames_reg base, uint32_t postinc, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A && base.bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t is_d = (base.bank == BANK_D) ? 1u : 0u;
   uint32_t bcode = base.num >> 1u;
   uint32_t sa2_m = ((base.num & 1u) << 1u) | (postinc ? 1u : 0u);

   uint32_t v = 0x0220250cu;
   v |= ((vb_field & 0x3fu) << 26);
   v |= (is_d << 19);
   v |= ((bcode & 0x7u) << 16);
   v |= ((sa2_m & 0x3u) << 14);
   v |= (packet_continue ? 1u : 0u);
   return (thames_encoded){v, 0, 0};
}

/* SA1++ form: VLD32B .D1 *An(SA1++),VBLx.
 * Example: VLD32B .D1 *A6(SA1++),VBL0 = 0xd213650c
 * Base: 0x0210000cu, mode byte 0x65, base_code = A.num/2. */
thames_encoded
asm_VLD32B_SA1(thames_reg base, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A)
      return THAMES_ENCODING_FAIL();

   if (dst.bank != BANK_VBL && dst.bank != BANK_VB)
      return THAMES_ENCODING_FAIL();
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t base_code = (base.num >> 1u) & 0x7u;

   uint32_t v = 0x0210000cu;
   v |= ((vb_field & 0x3Fu) << 26);
   v |= ((base_code & 0x7u) << 16);
   v |= ((base.num & 1u) << 15);
   v |= (0x65u << 8);
   v |= (packet_continue ? 1u : 0u);

   return (thames_encoded){v, 0, 0};
}
