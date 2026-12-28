/*
 * Copyright 2023 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */
#include <string.h>

#include "si_pipe.h"
#include "si_perfetto.h"
#include "si_tracepoints.h"

#ifdef HAVE_PERFETTO

#include "si_tracepoints_perfetto.h"

static const char *const si_queue_stage_names[SI_DS_QUEUE_STAGE_N_STAGES] = {
   "queue",
   "compute",
   "draw",
};

extern "C" {
static uint64_t
si_gpu_timestamp_ns(struct ac_ds_device *device)
{
   struct si_context *sctx = container_of(device, struct si_context, ds);

   return sctx->screen->b.get_timestamp(&sctx->screen->b);
}
}

#endif /* HAVE_PERFETTO */

#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_PERFETTO

/*
 * Trace callbacks, called from u_trace once the timestamps from GPU have been
 * collected.
 */

#define CREATE_DUAL_EVENT_CALLBACK(event_name, stage)                                             \
void si_ds_begin_##event_name(struct pipe_context *pctx, uint64_t ts_ns, uint16_t tp_idx,         \
                              const void *flush_data,                                             \
                              const struct trace_si_begin_##event_name *payload,                  \
                              const void *indirect_data)                                          \
{                                                                                                 \
   const struct si_ds_flush_data *flush = (const struct si_ds_flush_data *) flush_data;           \
   simple_mtx_lock(&flush->queue->device->perfetto_lock);                                         \
   ac_ds_begin_stage(&flush->queue->stages[stage], flush->queue->device, ts_ns, NULL, NULL);      \
   simple_mtx_unlock(&flush->queue->device->perfetto_lock);                                       \
}                                                                                                 \
                                                                                                  \
void si_ds_end_##event_name(struct pipe_context *pctx, uint64_t ts_ns, uint16_t tp_idx,           \
                            const void *flush_data,                                               \
                            const struct trace_si_end_##event_name *payload,                      \
                            const void *indirect_data)                                            \
{                                                                                                 \
   const struct si_ds_flush_data *flush = (const struct si_ds_flush_data *) flush_data;           \
   simple_mtx_lock(&flush->queue->device->perfetto_lock);                                         \
   ac_ds_end_stage(&flush->queue->stages[stage], flush->queue->device, ts_ns,                     \
                   flush->submission_id, payload,                                                 \
                   (void *)&trace_payload_as_extra_si_end_##event_name, getpid(),                 \
                   si_queue_stage_names, si_gpu_timestamp_ns);                                    \
   simple_mtx_unlock(&flush->queue->device->perfetto_lock);                                       \
}                                                                                                 \

CREATE_DUAL_EVENT_CALLBACK(draw, SI_DS_QUEUE_STAGE_DRAW)
CREATE_DUAL_EVENT_CALLBACK(compute, SI_DS_QUEUE_STAGE_COMPUTE)

uint64_t si_ds_begin_submit(struct ac_ds_queue *queue)
{
   return ac_ds_boot_time_ns();
}

void si_ds_end_submit(struct ac_ds_queue *queue, uint64_t start_ts)
{
   ac_ds_end_submit(queue, start_ts, si_queue_stage_names, si_gpu_timestamp_ns);
}

#endif /* HAVE_PERFETTO */

static void si_driver_ds_init_once(void)
{
#ifdef HAVE_PERFETTO
#if DETECT_OS_ANDROID
   /* Android tooling expects this data source name. */
   ac_ds_register("gpu.renderstages");
#else
   ac_ds_register("gpu.renderstages.amd");
#endif
#endif
}

static once_flag si_driver_ds_once_flag = ONCE_FLAG_INIT;

void si_driver_ds_init(void)
{
   call_once(&si_driver_ds_once_flag, si_driver_ds_init_once);
   si_gpu_tracepoint_config_variable();
}

void si_ds_flush_data_init(struct si_ds_flush_data *data, struct ac_ds_queue *queue,
                           uint64_t submission_id)
{
   memset(data, 0, sizeof(*data));

   data->queue = queue;
   data->submission_id = submission_id;

   u_trace_init(&data->trace, queue->device->trace_context);
}

void si_ds_flush_data_fini(struct si_ds_flush_data *data)
{
   u_trace_fini(&data->trace);
}

#ifdef __cplusplus
}
#endif
