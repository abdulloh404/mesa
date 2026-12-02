/*
 * Copyright (c) 2012-2015 Etnaviv Project
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Wladimir J. van der Laan <laanwj@gmail.com>
 */

#pragma once

#include <stdint.h>

#include "etna_blit.h"
#include "etna_core_info.h"
#include "layout/eil.h"

#ifdef __cplusplus
extern "C" {
#endif

/* All RS operations must have width%16 = 0 */
#define ETNA_RS_WIDTH_MASK (16 - 1)
/* RS tiled operations must have height%4 = 0 */
#define ETNA_RS_HEIGHT_MASK (3)

/* Upper limit of the words that etna_rs_emit(..) writes */
#define ETNA_RS_EMIT_WORDS 38
#define ETNA_RS_YUV_TILE_WORDS 30

struct etna_rs_op {
   uint8_t downsample_x : 1; /* Downsample in x direction */
   uint8_t downsample_y : 1; /* Downsample in y direction */
   uint8_t downsample_one_sample : 1; /* Copy sample 0, do not average */
   uint8_t source_ts_valid : 1;
   uint8_t source_ts_mode : 1;
   uint8_t source_ts_compressed : 1;

   uint8_t source_format; /* RS_FORMAT_XXX */
   enum eil_tiling source_tiling;
   enum eil_tiling dest_tiling;
   uint8_t dest_format; /* RS_FORMAT_XXX */
   uint8_t swap_rb;
   uint8_t flip;
   void *source;
   uint32_t source_offset;
   uint32_t source_stride;
   uint32_t source_padded_width; /* total padded width (only needed for source) */
   uint32_t source_padded_height; /* total padded height */
   void *dest;
   uint32_t dest_offset;
   uint32_t dest_stride;
   uint32_t dest_padded_height; /* total padded height */
   uint32_t width; /* source width */
   uint32_t height; /* source height */
   uint32_t dither[2];
   uint32_t clear_bits;
   uint32_t clear_mode; /* VIVS_RS_CLEAR_CONTROL_MODE_XXX */
   uint32_t clear_value[4];
   uint32_t tile_count;
   uint8_t aa;
   uint8_t endian_mode; /* ENDIAN_MODE_XXX */
};

/* treat this as opaque structure */
struct etna_rs_state {
   uint8_t source_ts_valid : 1;
   uint8_t single_buffer : 1;
   uint8_t downsample_one_sample : 1;
   uint32_t RS_CONFIG;
   uint32_t RS_SOURCE_STRIDE;
   uint32_t RS_DEST_STRIDE;
   uint32_t RS_WINDOW_SIZE;
   uint32_t RS_DITHER[2];
   uint32_t RS_CLEAR_CONTROL;
   uint32_t RS_FILL_VALUE[4];
   uint32_t RS_EXTRA_CONFIG;
   uint32_t RS_PIPE_OFFSET[2];
   uint32_t RS_KICKER_INPLACE; /* Set if source is destination */

   struct etna_blit_addr source[2];
   struct etna_blit_addr dest[2];
};

/* compile RS state struct */
void
etna_rs_compile(const struct etna_core_info *info, struct etna_rs_state *cs,
                const struct etna_rs_op *rs);

void
etna_rs_emit(const struct etna_core_info *info,
             const struct etna_blit_emitter *emitter,
             const struct etna_rs_state *cs);

void
etna_rs_emit_yuv_tile(const struct etna_blit_emitter *emitter,
                      const struct etna_yuv_tile_op *op);

#ifdef __cplusplus
}
#endif
