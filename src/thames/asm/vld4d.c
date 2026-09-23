/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Base register encoding for offset=0 uses bits[19:15] = {is_d_bank, reg_num[3:0]}.
// Production binary paths for specific bases (PC, D15, A10, A12) with non-zero
// offsets use the XML-generated encoding with CSTX.

#include "vld4d.h"
#include "c7x_encoder.h"

static uint32_t
vld4d_encode(uint32_t vb_field, uint32_t offset_code, uint32_t base_code, uint32_t base_mode, uint32_t packet_continue)
{
   return c7x_encode_vld4d((c7x_vld4d_fields){
      .vb_reg = vb_field,
      .offset_code = offset_code,
      .base_code = base_code,
      .base_mode = base_mode,
      .packet_continue = packet_continue ? 1u : 0u,
   });
}

thames_encoded
asm_VLD4D(thames_reg base, uint32_t offset, thames_reg dst, uint32_t packet_continue)
{
   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   /* General path for small offsets: works for any A-bank or D-bank base.
    * offset=0x00: base constant 0x0200056c
    * offset=0x20: same with bit 22 set (1 access unit = 32 bytes).
    * bits[19:15] = {is_d_bank, reg_num[3:0]}. */
   if ((offset == 0u || offset == 0x20u) && (base.bank == BANK_A || base.bank == BANK_D)) {
      uint32_t is_d_bank = (base.bank == BANK_D) ? 1u : 0u;
      uint32_t base_num = base.num & 0xFu;
      uint32_t v = 0x0200056cu;
      v |= ((vb_field & 0x3Fu) << 26);
      v |= (is_d_bank << 19);
      v |= (base_num << 15);
      if (offset == 0x20u)
         v |= (1u << 22);
      v |= (packet_continue ? 1u : 0u);
      return (thames_encoded){v, 0, 0};
   }

   /* Production binary paths for specific bases with non-zero offsets */
   if (base.bank == BANK_PC) {
      /* *PC(offset) — always emits CSTX1 (bit25 is set in the instruction word) */
      uint32_t offset_code = 0x40u + (((offset >> 2u) & 0x7u) << 3u);
      uint32_t word = vld4d_encode(vb_field, offset_code, 7u, 0x95u, packet_continue);
      uint32_t cstx_val = offset >> 5u;
      return thames_make_cstx(word, THAMES_UNIT_D1, cstx_val);
   }

   if (base.bank == BANK_D && base.num == 15u) {
      /* *D15(offset) — small offsets fit in the instruction word; large ones need CSTX */
      if (offset <= 0xF8u) {
         uint32_t offset_code = 0x41u + (offset >> 2u);
         return (thames_encoded){vld4d_encode(vb_field, offset_code, 7u, 0x85u, packet_continue), 0};
      }
      uint32_t oc_cstx = 0x41u | ((offset & 0x1cu) << 1u);
      uint32_t word = vld4d_encode(vb_field, oc_cstx, 7u, 0x95u, packet_continue);
      return thames_make_cstx(word, THAMES_UNIT_D1, offset >> 5u);
   }

   if (base.bank == BANK_A && base.num == 10u) {
      /* *A10(offset) — offset encoded entirely via CSTX.
       * offset_code low bits encode alignment within the 32-byte CSTX unit. */
      uint32_t oc = 0x40u | ((offset & 0x1cu) << 1u);
      uint32_t word = vld4d_encode(vb_field, oc, 5u, 0x15u, packet_continue);
      if (offset >= 0x20u)
         return thames_make_cstx(word, THAMES_UNIT_D1, offset >> 5);
      return (thames_encoded){word, 0, 0};
   }

   if (base.bank == BANK_A && base.num == 12u) {
      /* *A12(offset) — offset encoded entirely via CSTX.
       * offset_code low bits encode alignment within the 32-byte CSTX unit. */
      uint32_t oc = 0x40u | ((offset & 0x1cu) << 1u);
      uint32_t word = vld4d_encode(vb_field, oc, 6u, 0x15u, packet_continue);
      if (offset >= 0x20u)
         return thames_make_cstx(word, THAMES_UNIT_D1, offset >> 5);
      return (thames_encoded){word, 0, 0};
   }

   /* General A-bank path: offset_code = 0x40 + (offset >> 2), base_code = reg/2.
    * Non-CSTX range: only when offset is a multiple of 32 AND oc fits in 7 bits.
    * CSTX range: when offset is NOT a multiple of 32 (non-zero remainder within
    *   a 32-byte block), or when oc > 0x7F (offset > 0xFC).
    * CSTX oc encodes the sub-32-byte alignment: 0x40 | ((offset & 0x1f) << 1).
    * base_mode for non-CSTX: 0x85 when base reg is odd, 0x05 when even.
    * base_mode for CSTX:     0x95 when base reg is odd, 0x15 when even. */
   if (base.bank == BANK_A) {
      uint32_t base_code = base.num / 2u;
      uint32_t oc = 0x40u + (offset >> 2u);
      if ((offset & 0x1fu) == 0u && oc <= 0x7Fu) {
         uint32_t bm_ncstx = (base.num & 1u) ? 0x85u : 0x05u;
         return (thames_encoded){vld4d_encode(vb_field, oc, base_code, bm_ncstx, packet_continue), 0};
      }
      uint32_t oc_cstx = 0x40u | ((offset & 0x1fu) << 1u);
      uint32_t bm_cstx = (base.num & 1u) ? 0x95u : 0x15u;
      uint32_t word = vld4d_encode(vb_field, oc_cstx, base_code, bm_cstx, packet_continue);
      return thames_make_cstx(word, THAMES_UNIT_D1, offset >> 5u);
   }

   /* General D-bank path: non-CSTX for small offsets, CSTX for large.
    * offset_code = 0x41 + (offset >> 2) (D-bank indicator bit0=1).
    * base_mode bit7 = reg_num LSB: even→0x05, odd→0x85.
    * D15 has its own handler above; this covers D0-D14 (and D15 as fallthrough). */
   if (base.bank == BANK_D) {
      uint32_t base_code = base.num / 2u;
      uint32_t bm = (base.num & 1u) ? 0x85u : 0x05u;
      uint32_t oc = 0x41u + (offset >> 2u);
      if (oc <= 0x7Fu) {
         return (thames_encoded){vld4d_encode(vb_field, oc, base_code, bm, packet_continue), 0};
      }
      uint32_t oc_cstx = 0x41u | ((offset & 0x1cu) << 1u);
      uint32_t bm_cstx = (base.num & 1u) ? 0x95u : 0x15u;
      uint32_t word = vld4d_encode(vb_field, oc_cstx, base_code, bm_cstx, packet_continue);
      return thames_make_cstx(word, THAMES_UNIT_D1, offset >> 5u);
   }

   return THAMES_ENCODING_FAIL();
}

/* SA1++ form: VLD4D .D1 *An(SA1++),VBx
 * Example: VLD4D .D1 *A4(SA1++),VB0 = 0x4212656c
 * base_word = 0x0210656c: offset_code=0x42, base_mode=0x65 (SA1++ tag), opcode=0x6c.
 * base_code = base.num >> 1; only A-bank supported. */
thames_encoded
asm_VLD4D_SA1_PI(thames_reg base, thames_reg dst, uint32_t packet_continue)
{
   if (base.bank != BANK_A)
      return THAMES_ENCODING_FAIL();

   uint32_t vb_field = c7x_vec_reg_field(dst);
   if (vb_field == 0u)
      return THAMES_ENCODING_FAIL();

   uint32_t base_code = (base.num >> 1u) & 0x7u;
   uint32_t w = 0x0210656cu;
   w |= (vb_field & 0x3fu) << 26;
   w |= (base_code & 0x7u) << 16;
   w |= (base.num & 1u) << 15;
   w |= (packet_continue ? 1u : 0u);
   return (thames_encoded){w, 0, 0};
}
