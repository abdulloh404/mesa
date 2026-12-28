/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// Formula translated from encode/vdupb.py.
//
// Four forms:
//   L2  BLn, VBx  – BL src (same-side)
//   L2  Bn,  VBx  – scalar B src on L unit (same-side)
//   L2X An,  VBx  – scalar A src on L unit (cross-path)
//   S2  Bn,  VBx  – scalar B src on S unit

#include "vdupb.h"
#include "c7x_encoder.h"

/* dst vector register: top4 + opcode from flat vb_num */
static inline uint32_t
vdupb_top4(uint32_t vb_num)
{
   return vb_num / 4u;
}
static inline uint32_t
vdupb_opc(uint32_t vb_num)
{
   return (vb_num % 4u) << 4u;
}

/* Unit code: L1/L2 = 1, S1/S2 = 3 (side bit is in high6) */
static uint32_t
vdupb_unit_code(thames_unit unit)
{
   switch (unit) {
   case THAMES_UNIT_L1:
   case THAMES_UNIT_L2:
      return 1u;
   case THAMES_UNIT_S1:
   case THAMES_UNIT_S2:
      return 3u;
   default:
      return 1u;
   }
}

/* Source operand encoding:
 *   BL src:         mid6 = (bl & 3) << 4,  high6 = 0x18 | (bl >> 2)
 *   Same-side B:    mid6 = (reg & 3) << 4, high6 = 0x10 | (reg >> 2)
 *   Cross-path A:   mid6 = (reg & 3) << 4, high6 = 0x14 | (reg >> 2)
 */
thames_encoded
asm_VDUPB(thames_unit unit, thames_reg src, uint32_t vb_num, uint32_t packet_continue)
{
   uint32_t hi6_base;
   uint32_t src_num;

   if (src.bank == BANK_BL) {
      hi6_base = 0x18u;
      src_num = src.num;
   } else if (src.bank == BANK_A) {
      /* Cross-path: A-side register used on B-side (L2X/S2X) */
      hi6_base = 0x14u;
      src_num = src.num;
   } else {
      /* Same-side B scalar register */
      hi6_base = 0x10u;
      src_num = src.num;
   }

   return (thames_encoded){c7x_encode_vdupb((c7x_vdupb_fields){
                              .unknown_top4 = vdupb_top4(vb_num),
                              .opcode = vdupb_opc(vb_num),
                              .operand_low6 = 0x00u,
                              .operand_mid6 = (src_num & 0x3u) << 4u,
                              .operand_high6 = hi6_base | (src_num >> 2),
                              .unit = vdupb_unit_code(unit),
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
