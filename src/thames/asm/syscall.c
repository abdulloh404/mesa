/*
 * Copyright (c) 2026 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "syscall.h"
#include "c7x_encoder.h"

thames_encoded
asm_SYSCALL(thames_unit unit, uint32_t number, uint32_t packet_continue)
{
   if (unit != THAMES_UNIT_B1 || number > 0x3ffu)
      return THAMES_ENCODING_FAIL();

   return (thames_encoded){c7x_encode_syscall((c7x_syscall_fields){
                              .number = number,
                              .packet_continue = packet_continue ? 1u : 0u,
                           }),
                           0};
}
