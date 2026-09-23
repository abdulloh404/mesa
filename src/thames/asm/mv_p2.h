/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef C7X_MV_P2_H
#define C7X_MV_P2_H

#include "asm_types.h"

/* MV .P2 encoder — called from MV/MV_P dispatch when unit is P2. */
thames_encoded asm_MV_P2(uint32_t src_preg, uint32_t dst_preg, uint32_t packet_continue);

#endif
