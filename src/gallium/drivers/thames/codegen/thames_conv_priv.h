/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_CONV_PRIV_H
#define THAMES_CONV_PRIV_H

#include <stdalign.h>
#include <stdbool.h>
#include <stdint.h>

#include "util/macros.h"

#include "c7x_mma.h"
#include "c7x_strm.h"

#include "thames_codegen.h"

#define THAMES_CONV_BANK_ROWS THAMES_CONV_MMA_VECTOR

#define THAMES_CONV_TILE_ALIGN 128u
#define THAMES_CONV_TILE_GUARD 128u

#define CONV_BIAS_ROW THAMES_CONV_MMA_VECTOR

#define CONV_RAMP_TRANSFERS 16u
#define CONV_DRAIN_RECEIVES 16u

#define CONV_RAMP_RECEIVES 4u
#define CONV_DRAIN_STORES  4u

#define CONV_RAMP_BOUNDARY_WORDS 6u

#define CONV_RAMP_WORDS                                              \
   (1u + CONV_RAMP_TRANSFERS * 2u + (CONV_RAMP_RECEIVES - 1u) * 3u + \
    CONV_RAMP_BOUNDARY_WORDS)
#define CONV_STEADY_WORDS 7u

#define CONV_PIPELINE_STORES (CONV_DRAIN_RECEIVES + CONV_DRAIN_STORES)

#define CONV_PRELOAD_ROWS          THAMES_CONV_MMA_VECTOR
#define CONV_WARMUP_OPERATIONS     THAMES_CONV_MMA_VECTOR
#define CONV_LEAD_OPERATIONS       THAMES_CONV_MMA_VECTOR
#define CONV_GROUP_DRAIN_TRANSFERS THAMES_CONV_MMA_VECTOR

#define CONV_CONFIG_SIZE 64u
_Static_assert(sizeof(__SE_TEMPLATE_v1) == CONV_CONFIG_SIZE, "");
_Static_assert(sizeof(__SE_TEMPLATE_v2) == CONV_CONFIG_SIZE, "");
_Static_assert(sizeof(__SA_TEMPLATE_v1) == CONV_CONFIG_SIZE, "");
_Static_assert(sizeof(__HWA_CONFIG_REG_v1) == CONV_CONFIG_SIZE, "");

#define CONV_REG_TILE_BASE  THAMES_UNITS_REG_FILL_TILE_BASE
#define CONV_REG_STORE_BASE A10

#define CONV_REG_READ_BASE THAMES_UNITS_REG_FILL_READ_BASE

#define CONV_REG_WEIGHT_CURSOR      D8
#define CONV_REG_ACTIVATIONS_CURSOR D9
#define CONV_REG_BIAS_TABLE         A13
#define CONV_REG_SCALE_ROW          A8
#define CONV_REG_SHIFT_ROW          A9

#define CONV_REG_WEIGHT_BASE A5
#define CONV_REG_BIAS_BASE   D5
#define CONV_REG_SCALE_BASE  D7

#define CONV_REG_ZERO                  A15
#define CONV_REG_ONE                   A14
#define CONV_REG_OPEN_BIAS_PREDICATE   A0
#define CONV_REG_OPEN_SCALE_PREDICATE  A1
#define CONV_REG_GROUP_BIAS_PREDICATE  A2
#define CONV_REG_GROUP_SCALE_PREDICATE A0

#define CONV_REG_BIAS0   VBL2
#define CONV_REG_BIAS1   VBL1
#define CONV_REG_BIAS2   VB1
#define CONV_REG_BIAS3   VBL3
#define CONV_REG_SCALE   VB15
#define CONV_REG_SHIFT   VB14
#define CONV_REG_DISCARD VBL0

#define CONV_REG_STORE_COUNT        A6
#define CONV_REG_LOOP_COUNT         A0
#define CONV_REG_RESULT             VB0
#define CONV_REG_STORE_CURSOR       D0
#define CONV_REG_GROUP_STORE_ORIGIN A4
#define CONV_REG_PARAMS_BACKUP      A7
#define CONV_REG_GROUP_INDEX        A3
#define CONV_REG_GROUP_COUNT        A2
#define CONV_REG_CHUNK_INDEX        A11
#define CONV_REG_CHUNK_COUNT        A12

enum conv_chunk_kind {
   CONV_CHUNK_FULL,
   CONV_CHUNK_REMAINDER,
   CONV_CHUNK_KINDS,
};

struct conv_chunk {
   unsigned configs;
   unsigned tile_read;
   unsigned tile_write;
   unsigned tile_vectors;

   bool padded;
   unsigned fill;
   int activations_offset;
   unsigned shift_gap;

   unsigned stores;
   unsigned groups;
   unsigned skipped_stores;
};

struct conv_slice {
   unsigned first_group;
   unsigned groups;
};

struct conv_configs {
   alignas(CONV_CONFIG_SIZE) __SE_TEMPLATE_v2 weights_template;
   __SE_TEMPLATE_v2 activations_template;
   __SA_TEMPLATE_v1 store_template;
   __SA_TEMPLATE_v1 bias_table_template;
   __SA_TEMPLATE_v1 scale_table_template;
   __HWA_CONFIG_REG_v1 mma_config;
   uint8_t mma_offset[THAMES_CONV_MMA_VECTOR];
};

static inline unsigned
conv_count_tile_planes(const struct thames_operation *operation)
{
   if (operation->conv.input_is_nhwc)
      return 1u;

   return operation->ifm.channels;
}

static inline unsigned
conv_calc_window_reach(const struct thames_operation *operation, unsigned input_row_pitch)
{
   return operation->conv.padding.top * input_row_pitch + operation->conv.padding.left;
}

static inline unsigned
conv_calc_pixel_blocks(unsigned pixels)
{
   return DIV_ROUND_UP(pixels, THAMES_CONV_BLOCK_PIXELS);
}

static inline unsigned
conv_calc_slice_first_channel(const struct conv_slice *slice)
{
   return slice->first_group * THAMES_CONV_BANK_ROWS;
}

static inline unsigned
conv_count_channels_from_slice(const struct thames_operation *operation,
                               const struct conv_slice *slice)
{
   return operation->ofm.channels - conv_calc_slice_first_channel(slice);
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
                               const struct thames_tensor *output,
                               const struct conv_slice *slice);

void thames_conv_emit_body(struct thames_emitter *emitter,
                           const struct conv_chunk *chunk);

void thames_conv_emit_tile_pulse(struct thames_emitter *emitter,
                                 const struct thames_subgraph *subgraph,
                                 const struct thames_operation *operation);

void thames_conv_emit_tile_fill(struct thames_emitter *emitter,
                                const struct thames_subgraph *subgraph,
                                const struct thames_operation *operation,
                                const struct conv_chunk *chunk);

void thames_conv_emit_closes(struct thames_emitter *emitter);

void thames_conv_emit_pointwise(struct thames_emitter *emitter,
                                const struct thames_subgraph *subgraph,
                                const struct thames_operation *operation,
                                const struct conv_chunk *chunks);

void thames_conv_emit_windowed(struct thames_emitter *emitter,
                               const struct thames_subgraph *subgraph,
                               const struct thames_operation *operation,
                               const struct conv_chunk *chunks);

void thames_conv_emit_strided(struct thames_emitter *emitter,
                              const struct thames_operation *operation,
                              const struct conv_chunk *chunks,
                              const struct thames_tensor *input,
                              const struct thames_tensor *output);

#endif /* THAMES_CONV_PRIV_H */
