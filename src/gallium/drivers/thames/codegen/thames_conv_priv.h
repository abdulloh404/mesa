/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_CONV_PRIV_H
#define THAMES_CONV_PRIV_H

#include "util/macros.h"

#include "thames_codegen.h"

#define THAMES_CONV_BANK_ROWS THAMES_CONV_MMA_VECTOR

#define THAMES_CONV_TILE_ALIGN 128u
#define THAMES_CONV_TILE_GUARD 128u

#define CONV_BIAS_ROW THAMES_CONV_MMA_VECTOR

#define CONV_DRAIN_RECEIVES 16u

#define CONV_DRAIN_STORES  4u

#define CONV_PIPELINE_STORES (CONV_DRAIN_RECEIVES + CONV_DRAIN_STORES)

#define CONV_GROUP_DRAIN_TRANSFERS THAMES_CONV_MMA_VECTOR

static inline unsigned
conv_calc_pixel_blocks(unsigned pixels)
{
   return DIV_ROUND_UP(pixels, THAMES_CONV_BLOCK_PIXELS);
}

static inline unsigned
conv_calc_chunk_stores(const struct thames_conv *conv, unsigned blocks)
{
   return THAMES_CONV_BANK_ROWS * conv->input_banks * blocks;
}

static inline unsigned
conv_choose_skipped_stores(unsigned groups)
{
   if (groups == 1u)
      return CONV_PIPELINE_STORES;

   return CONV_PIPELINE_STORES + CONV_GROUP_DRAIN_TRANSFERS;
}

#endif /* THAMES_CONV_PRIV_H */
