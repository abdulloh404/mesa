/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "vst16h.h"
#include "c7x_encoder.h"

thames_encoded
asm_VST16H(thames_reg base_r, uint32_t packet_continue)
{
   uint32_t base_bank = base_r.bank, base_num = base_r.num;

   if (base_bank != BANK_A && base_bank != BANK_D)
      return THAMES_ENCODING_FAIL();

   /* bits[19:15] = {is_d_bank, reg_num[3:0]} (same layout as VST32B) */
   uint32_t is_d = (base_bank == BANK_D) ? 1u : 0u;
   uint32_t base5 = (is_d << 4) | (base_num & 0xFu);

   return (thames_encoded){c7x_encode_vst16h_sa((c7x_vst16h_sa_fields){
                              .base5 = base5,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

/* Immediate-offset form: VST16H .D2 VBx,*Dn(offset)
 * Encoding same as VST32B with bit 5 additionally set (0x20 = 16H type marker). */
#include "vst32b.h"
thames_encoded
asm_VST16H_OFF(thames_reg src, thames_reg base, uint32_t offset, uint32_t packet_continue)
{
   thames_encoded r = asm_VST32B(src, base, offset, packet_continue);
   r.word |= 0x20u;
   return r;
}
