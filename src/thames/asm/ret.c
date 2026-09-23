/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// RET encoder.

#include "ret.h"
#include "c7x_encoder.h"

thames_encoded
asm_RET(thames_unit unit)
{
   if (unit != THAMES_UNIT_B1) {
      return THAMES_ENCODING_FAIL();
   }

   return (thames_encoded){c7x_encode_ret((c7x_ret_fields){}), 0};
}
