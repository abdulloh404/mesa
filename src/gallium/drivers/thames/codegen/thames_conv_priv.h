/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_CONV_PRIV_H
#define THAMES_CONV_PRIV_H

#include <stdalign.h>
#include <stdint.h>

#include "util/macros.h"

#include "c7x_mma.h"
#include "c7x_strm.h"

#include "thames_codegen.h"

#define THAMES_CONV_BANK_ROWS THAMES_CONV_MMA_VECTOR

#define THAMES_CONV_TILE_ALIGN 128u
#define THAMES_CONV_TILE_GUARD 128u

#define CONV_BIAS_ROW THAMES_CONV_MMA_VECTOR

#define CONV_DRAIN_RECEIVES 16u

#define CONV_DRAIN_STORES  4u

#define CONV_PIPELINE_STORES (CONV_DRAIN_RECEIVES + CONV_DRAIN_STORES)

#define CONV_GROUP_DRAIN_TRANSFERS THAMES_CONV_MMA_VECTOR

#define CONV_CONFIG_SIZE 64u
_Static_assert(sizeof(__SE_TEMPLATE_v1) == CONV_CONFIG_SIZE, "");
_Static_assert(sizeof(__SE_TEMPLATE_v2) == CONV_CONFIG_SIZE, "");
_Static_assert(sizeof(__SA_TEMPLATE_v1) == CONV_CONFIG_SIZE, "");
_Static_assert(sizeof(__HWA_CONFIG_REG_v1) == CONV_CONFIG_SIZE, "");

enum conv_chunk_kind {
   CONV_CHUNK_FULL,
   CONV_CHUNK_REMAINDER,
};

struct conv_chunk {
   unsigned configs;
   unsigned tile_read;
   unsigned tile_write;
};

struct conv_configs {
   alignas(CONV_CONFIG_SIZE) __SE_TEMPLATE_v2 weights_template;
   __SE_TEMPLATE_v2 activations_template;
   __SA_TEMPLATE_v1 store_template;
   __SA_TEMPLATE_v1 bias_table_template;
   __SA_TEMPLATE_v1 scale_table_template;
   __HWA_CONFIG_REG_v1 mma_config;
};

static inline unsigned
conv_count_tile_planes(const struct thames_operation *operation)
{
   return operation->ifm.channels;
}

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

void thames_conv_build_configs(struct thames_subgraph *subgraph,
                               const struct thames_operation *operation,
                               struct conv_chunk *chunks,
                               const struct thames_tensor *input,
                               const struct thames_tensor *output);

#endif /* THAMES_CONV_PRIV_H */
