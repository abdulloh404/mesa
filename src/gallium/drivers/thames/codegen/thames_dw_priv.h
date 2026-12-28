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

#define DW_REG_READ_BASE        THAMES_UNITS_REG_FILL_READ_BASE
#define DW_REG_STORE_BASE       A10
#define DW_REG_DRAIN_STORE_BASE A2
#define DW_REG_SCALE_BASE       A8
#define DW_REG_BIAS_BASE        A7
#define DW_REG_SHIFT_BASE       A9
#define DW_REG_CHUNK_INDEX      A3
#define DW_REG_CHUNK_COUNT      A2
#define DW_REG_FIRST_RUN        AL0

#define DW_REG_TILE_BASE        THAMES_UNITS_REG_FILL_TILE_BASE
#define DW_REG_ACTIVATIONS_CURSOR D9
#define DW_REG_WEIGHT_PANEL     D8
#define DW_REG_RUN_STORE_BASE   D10
#define DW_REG_STORE_CURSOR     D0
#define DW_REG_RESULT           VB0
#define DW_REG_LOOP_COUNT       A0
#define DW_REG_WEIGHT           VBL0

#define DW_HWAOPEN_BIAS_LOW 0x8u
#define DW_HWAOPEN_SCALE    0xau
#define DW_HWAOPEN_SHIFT    0xbu

#define DW_CONFIGS_OFFSET(field) ((uint32_t)offsetof(struct dw_configs, field))

#define DW_MMA_SIZE     32u
#define DW_A_CLEAR_ROWS (64u - 3u)

#define DW_WARMUP_OPERATES  4u
#define DW_RAMP_TRANSFERS        16u
#define DW_RAMP_RECEIVES         4u
#define DW_WARMUP_WORDS     (DW_WARMUP_OPERATES * 2u)
#define DW_RAMP_WORDS            (DW_RAMP_TRANSFERS * 2u + DW_RAMP_RECEIVES * 3u)
#define DW_STEADY_WORDS     7u
#define DW_STEADY_WORDS_DECIMATE (DW_STEADY_WORDS + 1u)


#define DW_DECIMATE_STORE_LAG 4u
#define DW_REG_STORE_ROW     VB1
#define DW_REG_COLUMN_SELECT VB13

#define DW_DRAIN_CMAT         4u
#define DW_DRAIN_STORE_RECV   12u
#define DW_DRAIN_CLOSE_STORES 4u
#define DW_STORES_IN_FLIGHT   (DW_DRAIN_CMAT + DW_DRAIN_STORE_RECV + DW_DRAIN_CLOSE_STORES)


struct dw_chunk {
   unsigned configs;
   unsigned tile_read;
   unsigned tile_write;
   unsigned tile_vectors;
   unsigned column_select;

   unsigned fill;
   int activations_offset;
   bool decimate;

   unsigned taps;
   unsigned window_height;
   unsigned stores;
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
dw_choose_row_phase(const struct thames_operation *operation)
{
   if (operation->conv.padding.top == 0u)
      return 1u;

   return 0u;
}

static inline unsigned
dw_choose_column_phase(const struct thames_operation *operation)
{
   if (operation->conv.padding.left == 0u)
      return 1u;

   return 0u;
}

static inline unsigned
dw_calc_channel_panel_size(const struct thames_operation *operation)
{
   return operation->conv.window.height * operation->conv.window.height * operation->conv.window.width;
}

static inline unsigned
dw_calc_num_chunks(const struct thames_operation *operation)
{
   return operation->ofm.channels / operation->conv.chunk_channels;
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

void thames_dw_emit_bases(struct thames_emitter *emitter,
                          const struct thames_subgraph *subgraph,
                          const struct thames_operation *operation,
                          const struct thames_tensor *input,
                          const struct thames_tensor *output);

void thames_dw_open_units(struct thames_emitter *emitter, const struct dw_chunk *chunk);

void thames_dw_load_weight_bank(struct thames_emitter *emitter,
                                const struct dw_chunk *chunk, unsigned channels);

void thames_dw_emit_group_setup(struct thames_emitter *emitter);

void thames_dw_emit_run_store_base(struct thames_emitter *emitter);

void thames_dw_emit_body(struct thames_emitter *emitter, const struct dw_chunk *chunk);

void thames_dw_emit_group_backedge(struct thames_emitter *emitter);

void thames_dw_emit_chunk_advance(struct thames_emitter *emitter,
                                  const struct thames_operation *operation, unsigned loop);

void thames_dw_emit_closes(struct thames_emitter *emitter);

void thames_dw_emit_narrow(struct thames_emitter *emitter,
                           const struct thames_subgraph *subgraph,
                           const struct thames_operation *operation,
                           const struct dw_chunk *chunk,
                           const struct thames_tensor *input,
                           const struct thames_tensor *output);

void thames_dw_emit_wide(struct thames_emitter *emitter,
                         const struct thames_subgraph *subgraph,
                         const struct thames_operation *operation,
                         const struct dw_chunk *chunk,
                         const struct thames_tensor *input,
                         const struct thames_tensor *output);

static inline unsigned
dw_store_lag(const struct dw_chunk *chunk)
{
   if (chunk->decimate)
      return DW_DECIMATE_STORE_LAG;

   return 0u;
}

#endif /* THAMES_DW_PRIV_H */
