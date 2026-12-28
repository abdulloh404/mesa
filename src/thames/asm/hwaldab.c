/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// HWALDAB encoder.

#include "hwaldab.h"
#include "c7x_encoder.h"

/* SE0++,SE1++ — original fixed-operand form */
thames_encoded
asm_HWALDAB(thames_unit unit, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L2) {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_hwaldab((c7x_hwaldab_fields){
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}

/* SE0++,VBLn — stream-engine A-load into VBL register n */
thames_encoded
asm_HWALDAB_SE0PP_VBL(thames_unit unit, uint32_t vbl_num, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L2)
      return THAMES_ENCODING_FAIL();
   uint32_t v = 0x020fa602u | ((vbl_num & 0x7u) << 20) | (packet_continue ? 1u : 0u);
   return (thames_encoded){v, 0};
}

/* SE0++,VBn — stream-engine A-load into VB register n.  The destination
 * number is a four-bit field at bits[23:20] (VB0-VB15); the column-flow
 * execs run this load on .N2 as well as .L2, which only changes the unit
 * constant. */
thames_encoded
asm_HWALDAB_SE0PP_VB(thames_unit unit, uint32_t vb_num, uint32_t packet_continue)
{
   uint32_t base;
   if (unit == THAMES_UNIT_L2)
      base = 0x000fa602u;
   else if (unit == THAMES_UNIT_N2)
      base = 0x000fa14au;
   else
      return THAMES_ENCODING_FAIL();
   uint32_t v = base | ((vb_num & 0xFu) << 20) | (packet_continue ? 1u : 0u);
   return (thames_encoded){v, 0};
}

/* SE0++,VBMn — the .N2 unit reaches VBM where .L2 reaches VBL, so this
 * destination sub-bank exists only on .N2. */
thames_encoded
asm_HWALDAB_SE0PP_VBM(thames_unit unit, uint32_t vbm_num, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_N2 || thames_unit_alt_vec_bank(unit) != BANK_VBM)
      return THAMES_ENCODING_FAIL();
   uint32_t v = 0x020fa14au | ((vbm_num & 0xFu) << 20) | (packet_continue ? 1u : 0u);
   return (thames_encoded){v, 0};
}

/* VBLn,SE1++ — VBL register n as A-source, SE1 post-increment */
thames_encoded
asm_HWALDAB_VBL_SE1PP(thames_unit unit, uint32_t vbl_num, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L2)
      return THAMES_ENCODING_FAIL();
   uint32_t v = 0x03f82602u | ((vbl_num & 0x3u) << 14) | (packet_continue ? 1u : 0u);
   return (thames_encoded){v, 0};
}

/* SE0,SE1++ — SE0 without post-increment */
thames_encoded
asm_HWALDAB_SE0_SE1PP(thames_unit unit, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_L2)
      return THAMES_ENCODING_FAIL();
   uint32_t v = 0x03ff2602u | (packet_continue ? 1u : 0u);
   return (thames_encoded){v, 0};
}