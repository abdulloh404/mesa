/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWAOPEN encoder.

#include "hwaopen.h"
#include "c7x_encoder.h"

static uint32_t
hwaopen_open_fsm_c2(uint32_t imm, int is_vbm)
{
   return ((imm & 0x3u) << 2) | (is_vbm ? 0x2u : 0x0u);
}

thames_encoded
asm_HWAOPEN(thames_unit unit, thames_reg op1, thames_reg op2, uint32_t imm, uint32_t packet_continue,
            uint32_t predicated)
{
   if (unit == THAMES_UNIT_C2) {
      if (op1.bank != BANK_CUCR || (op2.bank != BANK_VBM && op2.bank != BANK_VB)) {
         return THAMES_ENCODING_FAIL();
      }

      int is_vbm = (op2.bank == BANK_VBM);
      if (is_vbm) {
         switch (op2.num) {
         case C7X_HWAOPEN_VBM_NUM_VBM0:
         case C7X_HWAOPEN_VBM_NUM_VBM1:
         case C7X_HWAOPEN_VBM_NUM_VBM2:
         case C7X_HWAOPEN_VBM_NUM_VBM3:
         case C7X_HWAOPEN_VBM_NUM_VBM7:
            break;
         default:
            return THAMES_ENCODING_FAIL();
         }
      }

      uint32_t open_fsm = hwaopen_open_fsm_c2(imm, is_vbm);
      uint32_t vbm_num = op2.num & 0xFu;
      /* CUCR pair index: 0=CUCR1:CUCR0, 1=CUCR3:CUCR2, 2=CUCR5:CUCR4, 3=CUCR7:CUCR6.
       * cucr_pair field at [19:16] = cucr_idx >> 1.
       * mma_sel field at [15:12] = MMA_SEL_MMA0 | ((cucr_idx & 1) << 3). */
      uint32_t cucr_idx;
      switch (op1.num) {
      case 0x12u:
         cucr_idx = 0u;
         break; /* CUCR1:CUCR0 */
      case 0x11u:
         cucr_idx = 1u;
         break; /* CUCR3:CUCR2 */
      case 0x21u:
         cucr_idx = 2u;
         break; /* CUCR5:CUCR4 */
      case 0x32u:
         cucr_idx = 3u;
         break; /* CUCR7:CUCR6 */
      default:
         return THAMES_ENCODING_FAIL();
      }
      uint32_t cucr_pair = cucr_idx >> 1u;
      uint32_t mma_sel = C7X_HWAOPEN_MMA_SEL_MMA0 | ((cucr_idx & 1u) << 3u);
      uint32_t creg = C7X_HWAOPEN_CREG_C2;

      return (thames_encoded){c7x_encode_hwaopen_c2((c7x_hwaopen_c2_fields){
                                 .open_fsm = open_fsm,
                                 .vbm_num = vbm_num,
                                 .cucr_pair = cucr_pair,
                                 .mma_sel = mma_sel,
                                 .creg = creg,
                                 .packet_continue = packet_continue ? 1u : 0u,
                              }),
                              0};
   }

   if (unit == THAMES_UNIT_L2) {
      if (!((op1.bank == BANK_VB || op1.bank == BANK_VBL) && (op2.bank == BANK_VB || op2.bank == BANK_VBL))) {
         return THAMES_ENCODING_FAIL();
      }

      uint32_t src2_is_vbl = (op2.bank == BANK_VBL) ? 1u : 0u;
      uint32_t open_fsm = ((imm & 0x3u) << 2) | (src2_is_vbl ? 0x2u : 0x0u);
      uint32_t src2_num = op2.num & 0xFu;
      uint32_t src1_hi_vbl = ((op1.bank == BANK_VBL) ? 1u : 0u) << 3;
      src1_hi_vbl |= (op1.num >> 2) & 0x3u;
      uint32_t src1_lo = ((op1.num & 0x3u) << 2) | 0x2u;
      uint32_t creg = (imm >> 2) & 0x3u;

      return (thames_encoded){c7x_encode_hwaopen_l2((c7x_hwaopen_l2_fields){
                                 .open_fsm = open_fsm,
                                 .src2_num = src2_num,
                                 .src1_hi_vbl = src1_hi_vbl,
                                 .src1_lo = src1_lo,
                                 .creg = creg,
                                 .packet_continue = packet_continue ? 1u : 0u,
                              }),
                              0};
   }

   return THAMES_ENCODING_FAIL();
}