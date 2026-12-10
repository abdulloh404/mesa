/*
 * Copyright (c) 2017 Etnaviv Project
 * Copyright (C) 2017 Zodiac Inflight Innovations
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Wladimir J. van der Laan <laanwj@gmail.com>
 */

#pragma once

#include <stdint.h>

#include "etna_blit.h"
#include "layout/eil.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Upper limits of the words that one operation takes */
#define ETNA_BLT_CLEAR_WORDS     48
#define ETNA_BLT_COPY_WORDS      46
#define ETNA_BLT_INPLACE_WORDS   22
#define ETNA_BLT_GENMIPMAP_WORDS (34 + 4 * (EIL_MAX_MIP_LEVELS - 1))
#define ETNA_BLT_FLUSH_WORDS     (2 * 2)  /* two cache flushes */
#define ETNA_BLT_YUV_TILE_WORDS  30

/* src/dest info for image operations */
struct etna_blt_surf {
   unsigned downsample_x : 1; /* Downsample in x direction */
   unsigned downsample_y : 1; /* Downsample in y direction */
   unsigned use_ts : 1;
   unsigned srgb : 1;
   struct etna_blit_addr addr;
   struct etna_blit_addr ts_addr;
   uint32_t format; /* BLT_FORMAT_* */
   uint32_t stride;
   enum eil_tiling tiling;
   uint32_t ts_clear_value[2];
   uint8_t swizzle[4]; /* TEXTURE_SWIZZLE_* */
   uint8_t ts_mode; /* TS_MODE_* */
   int8_t ts_compress_fmt; /* COLOR_COMPRESSION_FORMAT_* */
   uint8_t endian_mode; /* ENDIAN_MODE_* */
   uint8_t bpp; /* # bytes per pixel 1/2/4/8 - only used for CLEAR_IMAGE */
};

/** (Partial) image clear operation.
 */
struct etna_blt_clear_op {
   struct etna_blt_surf dest;
   uint32_t clear_value[2];
   uint32_t clear_bits[2]; /* bit mask of bits to clear */
   uint16_t rect_x;
   uint16_t rect_y;
   uint16_t rect_w;
   uint16_t rect_h;
};

/** Copy image operation.
 */
struct etna_blt_copy_op {
   unsigned flip_y : 1;
   unsigned downsample_one_sample : 1;
   struct etna_blt_surf src;
   struct etna_blt_surf dest;
   uint16_t src_x;
   uint16_t src_y;
   uint16_t dest_x;
   uint16_t dest_y;
   uint16_t rect_w;
   uint16_t rect_h;
};

/** Resolve-in-place operation.
 * Fills unfilled tiles.
 */
struct etna_blt_inplace_op {
   struct etna_blit_addr addr;
   struct etna_blit_addr ts_addr;
   uint32_t ts_clear_value[2];
   uint32_t num_tiles;
   uint8_t ts_mode; /* TS_MODE_* */
   uint8_t bpp;
};

struct etna_blt_genmipmap_op {
   struct etna_blt_surf src;
   uint16_t width;
   uint16_t height;

   uint8_t num_levels;
   uint32_t stride[EIL_MAX_MIP_LEVELS - 1];
   struct etna_blit_addr level[EIL_MAX_MIP_LEVELS - 1];
};

void
etna_blt_emit_clear(const struct etna_blit_emitter *emitter,
                    const struct etna_blt_clear_op *op);

void
etna_blt_emit_copy(const struct etna_blit_emitter *emitter,
                   const struct etna_blt_copy_op *op);

void
etna_blt_emit_inplace(const struct etna_blit_emitter *emitter,
                      const struct etna_blt_inplace_op *op);

void
etna_blt_emit_genmipmap(const struct etna_blit_emitter *emitter,
                        const struct etna_blt_genmipmap_op *op);

void
etna_blt_emit_yuv_tile(const struct etna_blit_emitter *emitter,
                       const struct etna_yuv_tile_op *op);

#ifdef __cplusplus
}
#endif
