/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Format: VSEL .L2 pred,src1,src2,dst
// Encoding: base 0x0000003a
//   [31:26] = dst_vbf (VBL=0x30+n, VBM=0x20+n, VB=n)
//   [25:20] = src2_vbf (VBL=0x20+n, VBM=n, VB=n)
//   [19:14] = src1_vbf (VBL=0x20+n, VBM=n, VB=n)
//   [13:8]  = (pred.num << 3) | 2
//   [0]     = packet_continue

#include "vsel.h"
#include "c7x_encoder.h"

static uint32_t
vsel_dst_vbf(thames_reg r)
{
   switch (r.bank) {
   case BANK_VBL:
      return 0x30u + r.num;
   case BANK_VBM:
      return 0x20u + r.num;
   default:
      return r.num; /* BANK_VB */
   }
}

static uint32_t
vsel_src_vbf(thames_reg r)
{
   switch (r.bank) {
   case BANK_VBL:
      return 0x20u + r.num;
   default:
      return r.num; /* BANK_VB or BANK_VBM */
   }
}

thames_encoded
asm_VSEL(thames_reg pred, thames_reg src1, thames_reg src2, thames_reg dst, uint32_t packet_continue)
{
   if (pred.bank != BANK_PRED)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_vsel((c7x_vsel_fields){.dst = vsel_dst_vbf(dst),
                                                             .src2 = vsel_src_vbf(src2),
                                                             .src1 = vsel_src_vbf(src1),
                                                             .pred = (pred.num << 3) | 2u,
                                                             .packet_continue = packet_continue}),
                           0, 0};
}
