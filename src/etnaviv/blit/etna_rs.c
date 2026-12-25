/*
 * Copyright (c) 2012-2017 Etnaviv Project
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Wladimir J. van der Laan <laanwj@gmail.com>
 */

#include "etna_blit_private.h"
#include "etna_rs.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "hw/state_3d.xml.h"

void
etna_rs_compile(const struct etna_core_info *info, struct etna_rs_state *cs,
                const struct etna_rs_op *rs)
{
   const bool pe_multitiled = eil_pe_multitiled(info);

   memset(cs, 0, sizeof(*cs));

   assert(rs->width <= ETNA_BLIT_MAX_COORD && rs->height <= ETNA_BLIT_MAX_COORD);

   /* TILED and SUPERTILED layout have their strides multiplied with 4 in RS */
   unsigned source_stride_shift = COND(rs->source_tiling != EIL_TILING_LINEAR, 2);
   unsigned dest_stride_shift = COND(rs->dest_tiling != EIL_TILING_LINEAR, 2);

   bool src_tiled = rs->source_tiling & EIL_TILING_BIT_TILE;
   bool dst_tiled = rs->dest_tiling & EIL_TILING_BIT_TILE;
   bool src_super = rs->source_tiling & EIL_TILING_BIT_SUPER;
   bool dst_super = rs->dest_tiling & EIL_TILING_BIT_SUPER;
   bool src_multi = rs->source_tiling & EIL_TILING_BIT_MULTI;
   bool dst_multi = rs->dest_tiling & EIL_TILING_BIT_MULTI;

   /* Vivante RS needs widths to be a multiple of 16 or bad things
    * happen, such as scribbing over memory, or the GPU hanging,
    * even for non-tiled formats.  As this is serious, use abort().
    */
   if (rs->width & ETNA_RS_WIDTH_MASK)
      abort();

   /* TODO could just pre-generate command buffer, would simply submit to one memcpy */
   cs->RS_CONFIG = VIVS_RS_CONFIG_SOURCE_FORMAT(rs->source_format) |
                   COND(rs->downsample_x, VIVS_RS_CONFIG_DOWNSAMPLE_X) |
                   COND(rs->downsample_y, VIVS_RS_CONFIG_DOWNSAMPLE_Y) |
                   COND(src_tiled, VIVS_RS_CONFIG_SOURCE_TILED) |
                   VIVS_RS_CONFIG_DEST_FORMAT(rs->dest_format) |
                   COND(dst_tiled, VIVS_RS_CONFIG_DEST_TILED) |
                   COND(rs->swap_rb, VIVS_RS_CONFIG_SWAP_RB) |
                   COND(rs->flip, VIVS_RS_CONFIG_FLIP);

   cs->RS_SOURCE_STRIDE = (rs->source_stride << source_stride_shift) |
                          COND(src_super, VIVS_RS_SOURCE_STRIDE_TILING) |
                          COND(src_multi, VIVS_RS_SOURCE_STRIDE_MULTI);

   if (etna_core_has_feature(info, ETNA_FEATURE_CACHE128B256BPERLINE))
      cs->RS_SOURCE_STRIDE |= VIVS_RS_SOURCE_STRIDE_TS_MODE(rs->source_ts_mode) |
                              COND(src_super, VIVS_RS_SOURCE_STRIDE_SUPER_TILED_NEW);
   else if ((rs->downsample_x || rs->downsample_y) && etna_core_has_feature(info, ETNA_FEATURE_SMALL_MSAA))
      cs->RS_SOURCE_STRIDE |= VIVS_RS_SOURCE_STRIDE_TS_MODE(TS_MODE_256B);

   /* Initially all pipes are set to the base address of the source and
    * destination buffer respectively. This will be overridden below as
    * necessary for the multi-pipe, multi-tiled case.
    */
   for (unsigned pipe = 0; pipe < info->gpu.pixel_pipes; ++pipe) {
      cs->source[pipe].bo = rs->source;
      cs->source[pipe].offset = rs->source_offset;
      cs->source[pipe].access = ETNA_BLIT_ACCESS_READ;

      cs->dest[pipe].bo = rs->dest;
      cs->dest[pipe].offset = rs->dest_offset;
      cs->dest[pipe].access = ETNA_BLIT_ACCESS_WRITE;

      cs->RS_PIPE_OFFSET[pipe] = VIVS_RS_PIPE_OFFSET_X(0) | VIVS_RS_PIPE_OFFSET_Y(0);
   }

   cs->RS_DEST_STRIDE = (rs->dest_stride << dest_stride_shift) |
                        COND(dst_super, VIVS_RS_DEST_STRIDE_TILING) |
                        COND(dst_multi, VIVS_RS_DEST_STRIDE_MULTI);

   if (etna_core_has_feature(info, ETNA_FEATURE_CACHE128B256BPERLINE))
      cs->RS_DEST_STRIDE |= COND(dst_super, VIVS_RS_DEST_STRIDE_SUPER_TILED_NEW);

   if (src_multi)
      cs->source[1].offset = rs->source_offset + rs->source_stride * rs->source_padded_height / 2;

   if (dst_multi)
      cs->dest[1].offset = rs->dest_offset + rs->dest_stride * rs->dest_padded_height / 2;

   cs->RS_WINDOW_SIZE = VIVS_RS_WINDOW_SIZE_WIDTH(rs->width) |
                        VIVS_RS_WINDOW_SIZE_HEIGHT(rs->height);

   /* use dual pipe mode when required */
   if (pe_multitiled &&
       !(rs->height & (rs->downsample_y ? 0xf : 0x7))) {
      cs->RS_WINDOW_SIZE = VIVS_RS_WINDOW_SIZE_WIDTH(rs->width) |
                              VIVS_RS_WINDOW_SIZE_HEIGHT(rs->height / 2);
      cs->RS_PIPE_OFFSET[1] = VIVS_RS_PIPE_OFFSET_X(0) | VIVS_RS_PIPE_OFFSET_Y(rs->height / 2);
   }

   cs->RS_DITHER[0] = rs->dither[0];
   cs->RS_DITHER[1] = rs->dither[1];
   cs->RS_CLEAR_CONTROL = VIVS_RS_CLEAR_CONTROL_BITS(rs->clear_bits) | rs->clear_mode;
   cs->RS_FILL_VALUE[0] = rs->clear_value[0];
   cs->RS_FILL_VALUE[1] = rs->clear_value[1];
   cs->RS_FILL_VALUE[2] = rs->clear_value[2];
   cs->RS_FILL_VALUE[3] = rs->clear_value[3];
   cs->RS_EXTRA_CONFIG = VIVS_RS_EXTRA_CONFIG_AA(rs->aa) |
                         VIVS_RS_EXTRA_CONFIG_ENDIAN(rs->endian_mode);

   /* If source the same as destination, and the hardware supports this,
    * do an in-place resolve to fill in unrendered tiles.
    */
   if (etna_core_has_feature(info, ETNA_FEATURE_SINGLE_BUFFER) &&
         rs->source == rs->dest &&
         rs->source_offset == rs->dest_offset &&
         rs->source_format == rs->dest_format &&
         rs->source_tiling == rs->dest_tiling &&
         src_super &&
         rs->source_stride == rs->dest_stride &&
         !rs->downsample_x && !rs->downsample_y &&
         !rs->swap_rb && !rs->flip &&
         !rs->clear_mode && rs->source_padded_width &&
         !rs->source_ts_compressed) {
      if (etna_core_has_feature(info, ETNA_FEATURE_CACHE128B256BPERLINE))
         cs->RS_EXTRA_CONFIG |= VIVS_RS_EXTRA_CONFIG_TS_MODE(rs->source_ts_mode);
      /* Total number of tiles (same as for autodisable) */
      cs->RS_KICKER_INPLACE = rs->tile_count;
   }
   cs->source_ts_valid = rs->source_ts_valid;
   cs->single_buffer = etna_core_has_feature(info, ETNA_FEATURE_SINGLE_BUFFER);
   cs->downsample_one_sample = rs->downsample_one_sample;

   if (cs->single_buffer)
      assert(!src_multi && !dst_multi);
}

#define EMIT_STATE(state_name, src_value) \
   etna_cs_coalesce_emit(emitter->cs, &coalesce, VIVS_##state_name, src_value)

#define EMIT_STATE_ADDR(state_name, src_value) \
   rs_coalesce_emit_addr(emitter, &coalesce, VIVS_##state_name, src_value)

static inline void
rs_coalesce_emit_addr(const struct etna_blit_emitter *emitter,
                      struct etna_cs_coalesce *coalesce, uint32_t reg,
                      const struct etna_blit_addr *addr)
{
   if (addr->bo) {
      etna_cs_coalesce_reg(emitter->cs, coalesce, reg, false);
      emitter->emit_addr(emitter->data, addr);
   }
}

void
etna_rs_emit(const struct etna_core_info *info,
             const struct etna_blit_emitter *emitter,
             const struct etna_rs_state *cs)
{
   struct etna_cs_coalesce coalesce;
   ASSERTED const uint32_t start = emitter->cs->offset;

   if (cs->RS_KICKER_INPLACE) {
      etna_cs_coalesce_start(emitter->cs, &coalesce);
      /* 0/1 */ EMIT_STATE(RS_EXTRA_CONFIG, cs->RS_EXTRA_CONFIG);
      /* 2/3 */ EMIT_STATE(RS_SOURCE_STRIDE, cs->RS_SOURCE_STRIDE);
      /* 4/5 */ EMIT_STATE(RS_KICKER_INPLACE, cs->RS_KICKER_INPLACE);
      etna_cs_coalesce_end(emitter->cs, &coalesce);
   } else if (info->gpu.pixel_pipes > 1 ||
              etna_core_has_feature(info, ETNA_FEATURE_RS_NEW_BASEADDR)) {
      etna_cs_coalesce_start(emitter->cs, &coalesce);
      /* 0/1 */ EMIT_STATE(RS_CONFIG, cs->RS_CONFIG);
      /* 2/3 */ EMIT_STATE(RS_SOURCE_STRIDE, cs->RS_SOURCE_STRIDE);
      /* 4/5 */ EMIT_STATE(RS_DEST_STRIDE, cs->RS_DEST_STRIDE);
      /* 6/7 */ EMIT_STATE_ADDR(RS_PIPE_SOURCE_ADDR(0), &cs->source[0]);
      if (cs->RS_SOURCE_STRIDE & VIVS_RS_SOURCE_STRIDE_MULTI) {
         /*8 */ EMIT_STATE_ADDR(RS_PIPE_SOURCE_ADDR(1), &cs->source[1]);
         /*9 - pad */
      }
      /*10/11*/ EMIT_STATE_ADDR(RS_PIPE_DEST_ADDR(0), &cs->dest[0]);
      if (cs->RS_DEST_STRIDE & VIVS_RS_DEST_STRIDE_MULTI) {
         /*12*/ EMIT_STATE_ADDR(RS_PIPE_DEST_ADDR(1), &cs->dest[1]);
         /*13 - pad */
      }
      /*14/15*/ EMIT_STATE(RS_PIPE_OFFSET(0), cs->RS_PIPE_OFFSET[0]);
      /*16   */ EMIT_STATE(RS_PIPE_OFFSET(1), cs->RS_PIPE_OFFSET[1]);
      /*17 - pad */
      /*18/19*/ EMIT_STATE(RS_WINDOW_SIZE, cs->RS_WINDOW_SIZE);
      /*20/21*/ EMIT_STATE(RS_DITHER(0), cs->RS_DITHER[0]);
      /*22   */ EMIT_STATE(RS_DITHER(1), cs->RS_DITHER[1]);
      /*23 - pad */
      /*24/25*/ EMIT_STATE(RS_CLEAR_CONTROL, cs->RS_CLEAR_CONTROL);
      /*26   */ EMIT_STATE(RS_FILL_VALUE(0), cs->RS_FILL_VALUE[0]);
      /*27   */ EMIT_STATE(RS_FILL_VALUE(1), cs->RS_FILL_VALUE[1]);
      /*28   */ EMIT_STATE(RS_FILL_VALUE(2), cs->RS_FILL_VALUE[2]);
      /*29   */ EMIT_STATE(RS_FILL_VALUE(3), cs->RS_FILL_VALUE[3]);
      /*30/31*/ EMIT_STATE(RS_EXTRA_CONFIG, cs->RS_EXTRA_CONFIG);

      if (cs->single_buffer || cs->downsample_one_sample)
         EMIT_STATE(RS_SINGLE_BUFFER,
                    COND(cs->single_buffer, VIVS_RS_SINGLE_BUFFER_ENABLE) |
                    COND(cs->downsample_one_sample,VIVS_RS_SINGLE_BUFFER_DOWNSAMPLE_ONE_SAMPLE));

      /*32/33*/ EMIT_STATE(RS_KICKER, 0xbeebbeeb);
      if (cs->single_buffer || cs->downsample_one_sample)
         EMIT_STATE(RS_SINGLE_BUFFER, 0x0);
      etna_cs_coalesce_end(emitter->cs, &coalesce);
   } else {
      etna_cs_coalesce_start(emitter->cs, &coalesce);
      /* 0/1 */ EMIT_STATE(RS_CONFIG, cs->RS_CONFIG);
      /* 2   */ EMIT_STATE_ADDR(RS_SOURCE_ADDR, &cs->source[0]);
      /* 3   */ EMIT_STATE(RS_SOURCE_STRIDE, cs->RS_SOURCE_STRIDE);
      /* 4   */ EMIT_STATE_ADDR(RS_DEST_ADDR, &cs->dest[0]);
      /* 5   */ EMIT_STATE(RS_DEST_STRIDE, cs->RS_DEST_STRIDE);
      /* 6/7 */ EMIT_STATE(RS_WINDOW_SIZE, cs->RS_WINDOW_SIZE);
      /* 8/9 */ EMIT_STATE(RS_DITHER(0), cs->RS_DITHER[0]);
      /*10   */ EMIT_STATE(RS_DITHER(1), cs->RS_DITHER[1]);
      /*11 - pad */
      /*12/13*/ EMIT_STATE(RS_CLEAR_CONTROL, cs->RS_CLEAR_CONTROL);
      /*14   */ EMIT_STATE(RS_FILL_VALUE(0), cs->RS_FILL_VALUE[0]);
      /*15   */ EMIT_STATE(RS_FILL_VALUE(1), cs->RS_FILL_VALUE[1]);
      /*16   */ EMIT_STATE(RS_FILL_VALUE(2), cs->RS_FILL_VALUE[2]);
      /*17   */ EMIT_STATE(RS_FILL_VALUE(3), cs->RS_FILL_VALUE[3]);
      /*18/19*/ EMIT_STATE(RS_EXTRA_CONFIG, cs->RS_EXTRA_CONFIG);
      /*20/21*/ EMIT_STATE(RS_KICKER, 0xbeebbeeb);
      etna_cs_coalesce_end(emitter->cs, &coalesce);
   }

   assert(emitter->cs->offset - start <= ETNA_RS_EMIT_WORDS);
}

void
etna_rs_emit_yuv_tile(const struct etna_blit_emitter *emitter,
                      const struct etna_yuv_tile_op *op)
{
   struct etna_cs *cs = emitter->cs;
   ASSERTED const uint32_t start = cs->offset;

   assert(op->width <= ETNA_BLIT_MAX_COORD && op->height <= ETNA_BLIT_MAX_COORD);

   etna_cs_set_state(cs, VIVS_YUV_CONFIG,
                     VIVS_YUV_CONFIG_SOURCE_FORMAT(op->format) | VIVS_YUV_CONFIG_ENABLE);
   etna_cs_set_state(cs, VIVS_YUV_WINDOW_SIZE,
                     VIVS_YUV_WINDOW_SIZE_HEIGHT(op->height) |
                     VIVS_YUV_WINDOW_SIZE_WIDTH(op->width));

   etna_blit_emit_yuv_plane(emitter, &op->planes[0], VIVS_YUV_Y_BASE, VIVS_YUV_Y_STRIDE);
   etna_blit_emit_yuv_plane(emitter, &op->planes[1], VIVS_YUV_U_BASE, VIVS_YUV_U_STRIDE);
   etna_blit_emit_yuv_plane(emitter, &op->planes[2], VIVS_YUV_V_BASE, VIVS_YUV_V_STRIDE);
   etna_blit_emit_yuv_plane(emitter, &op->dst, VIVS_YUV_DEST_BASE, VIVS_YUV_DEST_STRIDE);

   /* configure RS */
   etna_cs_set_state(cs, VIVS_RS_CONFIG, 0);
   etna_cs_set_state(cs, VIVS_RS_SOURCE_STRIDE, 0);
   etna_cs_set_state(cs, VIVS_RS_CLEAR_CONTROL, 0);

   /* trigger resolve */
   etna_cs_set_state(cs, VIVS_RS_KICKER, 0xbadabeeb);

   /* disable yuv tiller */
   etna_cs_set_state(cs, VIVS_YUV_CONFIG, 0x0);

   assert(cs->offset - start <= ETNA_RS_YUV_TILE_WORDS);
}
