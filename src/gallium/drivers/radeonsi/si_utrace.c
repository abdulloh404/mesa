/*
 * Copyright 2023 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "si_utrace.h"
#include "si_perfetto.h"
#include "amd/common/ac_gpu_info.h"

#include "util/u_trace_gallium.h"


static bool si_utrace_record_ts(struct u_trace *trace, void *cs, void *timestamps,
                                uint64_t offset_B, uint32_t flags)
{
   struct si_context *ctx = container_of(trace, struct si_context, trace);
   struct pipe_resource *buffer = timestamps;
   struct si_resource *ts_bo = si_resource(buffer);

   if (ctx->gfx_cs.current.buf == ctx->last_timestamp_cmd &&
       ctx->gfx_cs.current.cdw == ctx->last_timestamp_cmd_cdw)
      return false;

   si_emit_ts(ctx, ts_bo, offset_B);
   ctx->last_timestamp_cmd = ctx->gfx_cs.current.buf;
   ctx->last_timestamp_cmd_cdw = ctx->gfx_cs.current.cdw;

   return true;
}

static uint64_t si_utrace_read_ts(struct u_trace_context *utctx, void *timestamps,
                                  uint64_t offset_B, uint32_t flags, void *flush_data)
{
   struct si_context *ctx = container_of(utctx->pctx, struct si_context, b);
   struct pipe_resource *buffer = timestamps;

   uint64_t *ts = (uint64_t *)((char *)si_buffer_map(ctx, si_resource(buffer), PIPE_MAP_READ) + offset_B);

   /* Don't translate the no-timestamp marker: */
   if (*ts == U_TRACE_NO_TIMESTAMP)
      return U_TRACE_NO_TIMESTAMP;

   return *ts * 1000000.0 / ctx->screen->info.clock_crystal_freq;
}

static void si_utrace_delete_flush_data(struct u_trace_context *utctx, void *flush_data)
{
   free(flush_data);
}

void si_utrace_init(struct si_context *sctx)
{
   u_trace_pipe_context_init(&sctx->trace_context, &sctx->b,
                             sizeof(uint64_t), 0, si_utrace_record_ts,
                             si_utrace_read_ts, NULL, NULL,
                             si_utrace_delete_flush_data);
   ac_ds_device_init(&sctx->ds, &sctx->screen->info, AC_DS_API_OPENGL,
                     &sctx->trace_context);

   ac_ds_queue_init(&sctx->ds, &sctx->ds_queue, sctx->ds_stages,
                    SI_DS_QUEUE_STAGE_N_STAGES, "%s", "render");
}

void si_utrace_fini(struct si_context *sctx)
{
   u_trace_context_fini(&sctx->trace_context);
   ac_ds_device_fini(&sctx->ds);
   u_trace_fini(&sctx->trace);
}

void si_utrace_flush(struct si_context *sctx, uint64_t submission_id)
{
   struct si_ds_flush_data *flush_data = malloc(sizeof(*flush_data));
   if (!flush_data)
      return;

   si_ds_flush_data_init(flush_data, &sctx->ds_queue, submission_id);
   u_trace_flush(&sctx->trace, flush_data, U_TRACE_FRAME_UNKNOWN, false);
}
