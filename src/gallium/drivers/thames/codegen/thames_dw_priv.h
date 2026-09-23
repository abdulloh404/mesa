/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_DW_PRIV_H
#define THAMES_DW_PRIV_H

#include <stdbool.h>

#include "util/macros.h"

#include "thames_codegen.h"

static inline unsigned
dw_calc_channel_panel_size(const struct thames_operation *operation)
{
   return operation->conv.window.height * operation->conv.window.height * operation->conv.window.width;
}

#endif /* THAMES_DW_PRIV_H */
