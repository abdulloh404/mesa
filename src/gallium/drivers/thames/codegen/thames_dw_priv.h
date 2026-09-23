/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_DW_PRIV_H
#define THAMES_DW_PRIV_H

#include <stdalign.h>
#include <stdbool.h>
#include <stdint.h>

#include "util/macros.h"

#include "c7x_mma.h"
#include "c7x_strm.h"

#include "thames_codegen.h"

enum dw_walk {
   DW_WALK_NARROW,
   DW_WALK_WIDE,
};

#define DW_CONFIG_SIZE 64u
_Static_assert(sizeof(__SE_TEMPLATE_v1) == DW_CONFIG_SIZE, "");
_Static_assert(sizeof(__SE_TEMPLATE_v2) == DW_CONFIG_SIZE, "");
_Static_assert(sizeof(__SA_TEMPLATE_v1) == DW_CONFIG_SIZE, "");
_Static_assert(sizeof(__HWA_CONFIG_REG_v1) == DW_CONFIG_SIZE, "");

#define DW_MMA_OFFSET_SIZE   64u
#define DW_VPERM_CONTROL_SIZE 32u

struct dw_chunk {
   unsigned configs;
};

struct dw_configs {
   alignas(DW_CONFIG_SIZE) __SE_TEMPLATE_v2 weights_template;
   __SE_TEMPLATE_v2 activations_template;
   __SA_TEMPLATE_v1 store_template;
   __SA_TEMPLATE_v1 counter_template;
   __SA_TEMPLATE_v1 scale_table_template;
   __HWA_CONFIG_REG_v1 mma_config;
   __HWA_CONFIG_REG_v1 mma_config_bank_preload;
   __HWA_CONFIG_REG_v1 mma_config_steady;
   uint8_t mma_offset[DW_MMA_OFFSET_SIZE];
   uint8_t broadcast_low[DW_VPERM_CONTROL_SIZE];
   uint8_t bias_word[DW_VPERM_CONTROL_SIZE];
   uint8_t scale_shift_narrow[DW_VPERM_CONTROL_SIZE];
   uint8_t bias_narrow[DW_VPERM_CONTROL_SIZE];
   __SE_TEMPLATE_v1 tile_read_template;
   __SA_TEMPLATE_v1 tile_write_template;
};

static inline unsigned
dw_calc_channel_panel_size(const struct thames_operation *operation)
{
   return operation->conv.window.height * operation->conv.window.height * operation->conv.window.width;
}

static inline enum dw_walk
dw_choose_walk(const struct thames_operation *operation)
{
   if (dw_calc_padded_width(operation) > THAMES_DW_MMA_VECTOR)
      return DW_WALK_WIDE;

   return DW_WALK_NARROW;
}

void thames_dw_build_configs(struct thames_subgraph *subgraph,
                             const struct thames_operation *operation,
                             struct dw_chunk *chunk,
                             const struct thames_tensor *input);

#endif /* THAMES_DW_PRIV_H */
