/*
 * Copyright 2024 Igalia, S.L.
 * SPDX-License-Identifier: MIT
 */

#include "etnaviv_context.h"
#include "etnaviv_emit.h"
#include "etnaviv_yuv.h"

#include "blit/etna_blit.h"

static struct etna_yuv_plane
etna_yuv_plane(struct etna_context *ctx, struct etna_resource *plane,
               enum etna_resource_status status)
{
   etna_resource_used(ctx, &plane->base, status);

   return (struct etna_yuv_plane) {
      .addr = {
         .bo = plane->bo,
         .offset = plane->levels[0].offset,
         .access = (status == ETNA_PENDING_WRITE) ? ETNA_BLIT_ACCESS_WRITE
                                                  : ETNA_BLIT_ACCESS_READ,
      },
      .stride = plane->levels[0].stride,
   };
}

bool
etna_try_yuv_blit(struct pipe_context *pctx,
                  const struct pipe_blit_info *blit_info)
{
   struct etna_context *ctx = etna_context(pctx);
   struct etna_cmd_stream *stream = ctx->stream;
   struct pipe_resource *src = blit_info->src.resource;
   struct etna_yuv_tile_op op = { 0 };
   ASSERTED unsigned num_planes;
   int idx = 0;

   assert(util_format_is_yuv(blit_info->src.format));
   assert(blit_info->dst.format == PIPE_FORMAT_YUYV);
   assert(blit_info->src.level == 0);
   assert(blit_info->dst.level == 0);

   op.height = blit_info->dst.box.height;
   op.width = blit_info->dst.box.width;

   switch (blit_info->src.format) {
   case PIPE_FORMAT_NV12:
      op.format = 0x1;
      num_planes = 2;
      break;
   default:
      return false;
   }

   while (src) {
      op.planes[idx++] = etna_yuv_plane(ctx, etna_resource(src),
                                        ETNA_PENDING_READ);
      src = src->next;
   }

   assert(idx == num_planes);

   op.dst = etna_yuv_plane(ctx, etna_resource(blit_info->dst.resource),
                           ETNA_PENDING_WRITE);

   etna_set_state(stream, VIVS_GL_FLUSH_CACHE,
                  VIVS_GL_FLUSH_CACHE_COLOR | VIVS_GL_FLUSH_CACHE_DEPTH);
   etna_stall(stream, SYNC_RECIPIENT_RA, SYNC_RECIPIENT_PE);

   etna_set_state(stream, VIVS_TS_FLUSH_CACHE, VIVS_TS_FLUSH_CACHE_FLUSH);
   etna_set_state(stream, VIVS_TS_MEM_CONFIG, 0);

   ctx->emit_yuv_tiler_state(ctx, &op);

   ctx->dirty |= ETNA_DIRTY_TS;

   return true;
}
