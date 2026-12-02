/*
 * Copyright (c) 2017 Etnaviv Project
 * Copyright (C) 2017 Zodiac Inflight Innovations
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Wladimir J. van der Laan <laanwj@gmail.com>
 */

#include "etna_blit_private.h"
#include "etna_blt.h"

#include <assert.h>

#include "hw/state_blt.xml.h"
#include "util/u_math.h"

static inline uint32_t
blt_tiling_bits(const struct etna_blt_surf *img)
{
   switch (img->tiling) {
   case EIL_TILING_LINEAR: return BLT_TILING_LINEAR;
   case EIL_TILING_TILED: return BLT_TILING_TILED;
   default: return BLT_TILING_SUPER_TILED;
   }
}

static inline uint32_t
blt_compute_stride_bits(const struct etna_blt_surf *img)
{
   return VIVS_BLT_DEST_STRIDE_TILING(blt_tiling_bits(img)) |
          VIVS_BLT_DEST_STRIDE_FORMAT(img->format) |
          VIVS_BLT_DEST_STRIDE_STRIDE(img->stride) |
          COND(img->downsample_x, VIVS_BLT_SRC_STRIDE_DOWNSAMPLE_X) |
          COND(img->downsample_y, VIVS_BLT_SRC_STRIDE_DOWNSAMPLE_Y);
}

static inline uint32_t
blt_compute_dest_img_config_bits(const struct etna_blt_surf *img)
{
   return BLT_DEST_IMAGE_CONFIG_TS_MODE(img->ts_mode) |
          COND(img->use_ts, BLT_DEST_IMAGE_CONFIG_TS) |
          COND(img->use_ts && img->ts_compress_fmt >= 0, BLT_DEST_IMAGE_CONFIG_COMPRESSION) |
          BLT_DEST_IMAGE_CONFIG_COMPRESSION_FORMAT(img->ts_compress_fmt) |
          COND(img->srgb, BLT_DEST_IMAGE_CONFIG_SRGB) |
          BLT_DEST_IMAGE_CONFIG_SWIZ_R(img->swizzle[0]) |
          BLT_DEST_IMAGE_CONFIG_SWIZ_G(img->swizzle[1]) |
          BLT_DEST_IMAGE_CONFIG_SWIZ_B(img->swizzle[2]) |
          BLT_DEST_IMAGE_CONFIG_SWIZ_A(img->swizzle[3]) |
          COND(img->tiling == EIL_TILING_SUPER_TILED, BLT_DEST_IMAGE_CONFIG_TO_SUPER_TILED);
}

static inline uint32_t
blt_compute_src_img_config_bits(const struct etna_blt_surf *img)
{
   return BLT_SRC_IMAGE_CONFIG_TS_MODE(img->ts_mode) |
          COND(img->use_ts, BLT_SRC_IMAGE_CONFIG_TS) |
          COND(img->use_ts && img->ts_compress_fmt >= 0, BLT_SRC_IMAGE_CONFIG_COMPRESSION) |
          BLT_SRC_IMAGE_CONFIG_COMPRESSION_FORMAT(img->ts_compress_fmt) |
          COND(img->srgb, BLT_SRC_IMAGE_CONFIG_SRGB) |
          BLT_SRC_IMAGE_CONFIG_SWIZ_R(img->swizzle[0]) |
          BLT_SRC_IMAGE_CONFIG_SWIZ_G(img->swizzle[1]) |
          BLT_SRC_IMAGE_CONFIG_SWIZ_B(img->swizzle[2]) |
          BLT_SRC_IMAGE_CONFIG_SWIZ_A(img->swizzle[3]) |
          COND(img->tiling == EIL_TILING_SUPER_TILED, BLT_SRC_IMAGE_CONFIG_FROM_SUPER_TILED);
}

static inline uint32_t
blt_compute_swizzle_bits(const struct etna_blt_surf *img, bool for_dest)
{
   uint32_t swiz = VIVS_BLT_SWIZZLE_SRC_R(img->swizzle[0]) |
                   VIVS_BLT_SWIZZLE_SRC_G(img->swizzle[1]) |
                   VIVS_BLT_SWIZZLE_SRC_B(img->swizzle[2]) |
                   VIVS_BLT_SWIZZLE_SRC_A(img->swizzle[3]);
   return for_dest ? (swiz << 12) : swiz;
}

/* Clear (part of) an image */
void
etna_blt_emit_clear(const struct etna_blit_emitter *emitter,
                    const struct etna_blt_clear_op *op)
{
   struct etna_cs *cs = emitter->cs;
   ASSERTED const uint32_t start = cs->offset;

   assert(op->dest.bpp);
   assert(etna_blit_range_valid(op->rect_x, op->rect_w));
   assert(etna_blit_range_valid(op->rect_y, op->rect_h));

   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000001);
   etna_cs_set_state(cs, VIVS_BLT_CONFIG, VIVS_BLT_CONFIG_CLEAR_BPP(op->dest.bpp-1));
   /* NB: blob sets format to 1 in dest/src config for clear, and the swizzle to RRRR.
    * does this matter? It seems to just be ignored. But if we run into issues with BLT
    * behaving stragely, it's something to look at.
    */
   etna_cs_set_state(cs, VIVS_BLT_DEST_STRIDE, blt_compute_stride_bits(&op->dest));
   etna_cs_set_state(cs, VIVS_BLT_DEST_CONFIG,
           blt_compute_dest_img_config_bits(&op->dest) |
           COND(op->dest.bpp == 8, BLT_DEST_IMAGE_CONFIG_64BPP_FORMAT));
   etna_blit_set_state_addr(emitter, VIVS_BLT_DEST_ADDR, &op->dest.addr);
   etna_cs_set_state(cs, VIVS_BLT_SRC_STRIDE, blt_compute_stride_bits(&op->dest));
   etna_cs_set_state(cs, VIVS_BLT_SRC_CONFIG,
           blt_compute_src_img_config_bits(&op->dest) |
           COND(op->dest.bpp == 8, BLT_SRC_IMAGE_CONFIG_64BPP_FORMAT));
   etna_blit_set_state_addr(emitter, VIVS_BLT_SRC_ADDR, &op->dest.addr);
   etna_cs_set_state(cs, VIVS_BLT_DEST_POS, VIVS_BLT_DEST_POS_X(op->rect_x) | VIVS_BLT_DEST_POS_Y(op->rect_y));
   etna_cs_set_state(cs, VIVS_BLT_IMAGE_SIZE, VIVS_BLT_IMAGE_SIZE_WIDTH(op->rect_w) | VIVS_BLT_IMAGE_SIZE_HEIGHT(op->rect_h));
   etna_cs_set_state(cs, VIVS_BLT_CLEAR_COLOR0, op->clear_value[0]);
   etna_cs_set_state(cs, VIVS_BLT_CLEAR_COLOR1, op->clear_value[1]);
   etna_cs_set_state(cs, VIVS_BLT_CLEAR_BITS0, op->clear_bits[0]);
   etna_cs_set_state(cs, VIVS_BLT_CLEAR_BITS1, op->clear_bits[1]);
   if (op->dest.use_ts) {
      etna_blit_set_state_addr(emitter, VIVS_BLT_DEST_TS, &op->dest.ts_addr);
      etna_blit_set_state_addr(emitter, VIVS_BLT_SRC_TS, &op->dest.ts_addr);
      etna_cs_set_state(cs, VIVS_BLT_DEST_TS_CLEAR_VALUE0, op->dest.ts_clear_value[0]);
      etna_cs_set_state(cs, VIVS_BLT_DEST_TS_CLEAR_VALUE1, op->dest.ts_clear_value[1]);
      etna_cs_set_state(cs, VIVS_BLT_SRC_TS_CLEAR_VALUE0, op->dest.ts_clear_value[0]);
      etna_cs_set_state(cs, VIVS_BLT_SRC_TS_CLEAR_VALUE1, op->dest.ts_clear_value[1]);
   }
   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_COMMAND, VIVS_BLT_COMMAND_COMMAND_CLEAR_IMAGE);
   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000000);

   assert(cs->offset - start <= ETNA_BLT_CLEAR_WORDS);
}

/* Copy (a subset of) an image to another image. */
void
etna_blt_emit_copy(const struct etna_blit_emitter *emitter,
                   const struct etna_blt_copy_op *op)
{
   struct etna_cs *cs = emitter->cs;
   ASSERTED const uint32_t start = cs->offset;

   assert(etna_blit_range_valid(op->src_x, op->rect_w));
   assert(etna_blit_range_valid(op->src_y, op->rect_h));
   assert(etna_blit_range_valid(op->dest_x, op->rect_w));
   assert(etna_blit_range_valid(op->dest_y, op->rect_h));

   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000001);
   etna_cs_set_state(cs, VIVS_BLT_CONFIG,
           VIVS_BLT_CONFIG_SRC_ENDIAN(op->src.endian_mode) |
           VIVS_BLT_CONFIG_DEST_ENDIAN(op->dest.endian_mode) |
           COND(op->downsample_one_sample, VIVS_BLT_CONFIG_DOWNSAMPLE_ONE_SAMPLE));
   etna_cs_set_state(cs, VIVS_BLT_SRC_STRIDE, blt_compute_stride_bits(&op->src));
   etna_cs_set_state(cs, VIVS_BLT_SRC_CONFIG,
           blt_compute_src_img_config_bits(&op->src) |
           COND(op->src.bpp == 8, BLT_SRC_IMAGE_CONFIG_64BPP_FORMAT));
   etna_cs_set_state(cs, VIVS_BLT_SWIZZLE,
           blt_compute_swizzle_bits(&op->src, false) |
           blt_compute_swizzle_bits(&op->dest, true));
   etna_cs_set_state(cs, VIVS_BLT_UNK140A0, 0x00040004);
   etna_cs_set_state(cs, VIVS_BLT_UNK1409C, 0x00400040);
   if (op->src.use_ts) {
      etna_blit_set_state_addr(emitter, VIVS_BLT_SRC_TS, &op->src.ts_addr);
      etna_cs_set_state(cs, VIVS_BLT_SRC_TS_CLEAR_VALUE0, op->src.ts_clear_value[0]);
      etna_cs_set_state(cs, VIVS_BLT_SRC_TS_CLEAR_VALUE1, op->src.ts_clear_value[1]);
   }
   etna_blit_set_state_addr(emitter, VIVS_BLT_SRC_ADDR, &op->src.addr);
   etna_cs_set_state(cs, VIVS_BLT_DEST_STRIDE, blt_compute_stride_bits(&op->dest));
   etna_cs_set_state(cs, VIVS_BLT_DEST_CONFIG,
         blt_compute_dest_img_config_bits(&op->dest) |
         BLT_DEST_IMAGE_CONFIG_UNK22 |
         COND(op->flip_y, BLT_DEST_IMAGE_CONFIG_FLIP_Y));
   assert(!op->dest.use_ts); /* Dest TS path doesn't work for copies? */
   etna_blit_set_state_addr(emitter, VIVS_BLT_DEST_ADDR, &op->dest.addr);
   etna_cs_set_state(cs, VIVS_BLT_SRC_POS, VIVS_BLT_DEST_POS_X(op->src_x) | VIVS_BLT_DEST_POS_Y(op->src_y));
   etna_cs_set_state(cs, VIVS_BLT_DEST_POS, VIVS_BLT_DEST_POS_X(op->dest_x) | VIVS_BLT_DEST_POS_Y(op->dest_y));
   etna_cs_set_state(cs, VIVS_BLT_IMAGE_SIZE, VIVS_BLT_IMAGE_SIZE_WIDTH(op->rect_w) | VIVS_BLT_IMAGE_SIZE_HEIGHT(op->rect_h));
   etna_cs_set_state(cs, VIVS_BLT_UNK14058, 0xffffffff);
   etna_cs_set_state(cs, VIVS_BLT_UNK1405C, 0xffffffff);
   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_COMMAND, VIVS_BLT_COMMAND_COMMAND_COPY_IMAGE);
   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000000);

   assert(cs->offset - start <= ETNA_BLT_COPY_WORDS);
}

/* Emit in-place resolve using BLT. */
void
etna_blt_emit_inplace(const struct etna_blit_emitter *emitter,
                      const struct etna_blt_inplace_op *op)
{
   struct etna_cs *cs = emitter->cs;
   ASSERTED const uint32_t start = cs->offset;

   assert(op->bpp > 0 && util_is_power_of_two_nonzero(op->bpp));

   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000001);
   etna_cs_set_state(cs, VIVS_BLT_CONFIG,
         VIVS_BLT_CONFIG_INPLACE_TS_MODE(op->ts_mode) |
         VIVS_BLT_CONFIG_INPLACE_BOTH |
         (util_logbase2(op->bpp) << VIVS_BLT_CONFIG_INPLACE_BPP__SHIFT));
   etna_cs_set_state(cs, VIVS_BLT_DEST_TS_CLEAR_VALUE0, op->ts_clear_value[0]);
   etna_cs_set_state(cs, VIVS_BLT_DEST_TS_CLEAR_VALUE1, op->ts_clear_value[1]);
   etna_blit_set_state_addr(emitter, VIVS_BLT_DEST_ADDR, &op->addr);
   etna_blit_set_state_addr(emitter, VIVS_BLT_DEST_TS, &op->ts_addr);
   etna_cs_set_state(cs, 0x14068, op->num_tiles);
   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_COMMAND, 0x00000004);
   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000000);

   assert(cs->offset - start <= ETNA_BLT_INPLACE_WORDS);
}

/* Emit genmipamp using BLT. */
void
etna_blt_emit_genmipmap(const struct etna_blit_emitter *emitter,
                        const struct etna_blt_genmipmap_op *op)
{
   struct etna_cs *cs = emitter->cs;
   ASSERTED const uint32_t start = cs->offset;

   assert(op->num_levels <= EIL_MAX_MIP_LEVELS - 1);
   assert(op->width <= ETNA_BLIT_MAX_COORD && op->height <= ETNA_BLIT_MAX_COORD);

   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000001);

   etna_cs_set_state(cs, VIVS_BLT_SRC_STRIDE, blt_compute_stride_bits(&op->src));
   etna_cs_set_state(cs, VIVS_BLT_SRC_CONFIG, blt_compute_src_img_config_bits(&op->src));
   if (op->src.use_ts) {
      etna_blit_set_state_addr(emitter, VIVS_BLT_SRC_TS, &op->src.ts_addr);
      etna_cs_set_state(cs, VIVS_BLT_SRC_TS_CLEAR_VALUE0, op->src.ts_clear_value[0]);
      etna_cs_set_state(cs, VIVS_BLT_SRC_TS_CLEAR_VALUE1, op->src.ts_clear_value[1]);
   }
   etna_blit_set_state_addr(emitter, VIVS_BLT_SRC_ADDR, &op->src.addr);

   etna_cs_set_state(cs, VIVS_BLT_DEST_CONFIG, blt_compute_dest_img_config_bits(&op->src));
   etna_cs_set_state(cs, VIVS_BLT_DEST_STRIDE, blt_compute_stride_bits(&op->src));

   etna_cs_set_state(cs, VIVS_BLT_IMAGE_SIZE,
           VIVS_BLT_IMAGE_SIZE_HEIGHT(op->height) |
           VIVS_BLT_IMAGE_SIZE_WIDTH(op->width));

   etna_cs_set_state(cs, VIVS_BLT_SWIZZLE,
           blt_compute_swizzle_bits(&op->src, false) |
           blt_compute_swizzle_bits(&op->src, true));

   for (unsigned i = 0; i < op->num_levels; i++) {
      etna_blit_set_state_addr(emitter, VIVS_BLT_MIP_ADDR(i), &op->level[i]);
      etna_cs_set_state(cs, VIVS_BLT_MIP_STRIDE(i), op->stride[i]);
   }

   etna_cs_set_state(cs, VIVS_BLT_MIPMAP_CONFIG,
           VIVS_BLT_MIPMAP_CONFIG_NUM(op->num_levels + 1) |
           VIVS_BLT_MIPMAP_CONFIG_UNK5);
   etna_cs_set_state(cs, VIVS_BLT_CONFIG, 0x0);

   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_COMMAND, VIVS_BLT_COMMAND_COMMAND_GEN_MIPMAPS);
   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000000);

   assert(cs->offset - start <= ETNA_BLT_GENMIPMAP_WORDS);
}
void
etna_blt_emit_yuv_tile(const struct etna_blit_emitter *emitter,
                       const struct etna_yuv_tile_op *op)
{
   struct etna_cs *cs = emitter->cs;
   ASSERTED const uint32_t start = cs->offset;

   assert(op->width <= ETNA_BLIT_MAX_COORD && op->height <= ETNA_BLIT_MAX_COORD);

   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000001);
   etna_cs_set_state(cs, VIVS_BLT_YUV_CONFIG,
                     VIVS_BLT_YUV_CONFIG_SOURCE_FORMAT(op->format) | VIVS_BLT_YUV_CONFIG_ENABLE);
   etna_cs_set_state(cs, VIVS_BLT_YUV_WINDOW_SIZE,
                     VIVS_BLT_YUV_WINDOW_SIZE_HEIGHT(op->height) |
                     VIVS_BLT_YUV_WINDOW_SIZE_WIDTH(op->width));

   etna_blit_emit_yuv_plane(emitter, &op->planes[0], VIVS_BLT_YUV_SRC_YADDR, VIVS_BLT_YUV_SRC_YSTRIDE);
   etna_blit_emit_yuv_plane(emitter, &op->planes[1], VIVS_BLT_YUV_SRC_UADDR, VIVS_BLT_YUV_SRC_USTRIDE);
   etna_blit_emit_yuv_plane(emitter, &op->planes[2], VIVS_BLT_YUV_SRC_VADDR, VIVS_BLT_YUV_SRC_VSTRIDE);
   etna_blit_emit_yuv_plane(emitter, &op->dst, VIVS_BLT_YUV_DEST_ADDR, VIVS_BLT_YUV_DEST_STRIDE);

   /* trigger resolve */
   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_COMMAND, VIVS_BLT_COMMAND_COMMAND_YUV_TILE);
   etna_cs_set_state(cs, VIVS_BLT_SET_COMMAND, 0x00000003);
   etna_cs_set_state(cs, VIVS_BLT_ENABLE, 0x00000000);

   assert(cs->offset - start <= ETNA_BLT_YUV_TILE_WORDS);
}
