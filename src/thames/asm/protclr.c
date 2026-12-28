/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// PROTCLR encoder.

#include "protclr.h"
#include "c7x_encoder.h"

thames_encoded
asm_PROTCLR(void)
{
   return (thames_encoded){c7x_encode_protclr((c7x_protclr_fields){}), 0};
}
