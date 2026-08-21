/*
 * Copyright 2025 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "radv_perfetto.h"
#include "radv_tracepoints.h"
#include "radv_device.h"
#include "radv_event_list.h"
#include "radv_physical_device.h"

#include "util/macros.h"

#ifdef HAVE_PERFETTO

#include "amd/common/ac_perfetto.h"

#include "radv_tracepoints_perfetto.h"

#define RADV_STAGE_NAME(suffix, name) name,
static const char *const radv_queue_stage_names[RADV_DS_QUEUE_STAGE_N_STAGES] = {
   RADV_STAGE_LIST(RADV_STAGE_NAME)
};
#undef RADV_STAGE_NAME

extern "C" {
static uint64_t
radv_gpu_timestamp_ns(struct ac_ds_device *device)
{
   struct radv_device *radv_device = container_of(device, struct radv_device, ds);
   struct vk_physical_device *vk_phys_device = radv_device->vk.physical;
   struct radv_physical_device *radv_phys_device =
      container_of(vk_phys_device, struct radv_physical_device, vk);
   uint32_t clock_crystal_freq = radv_phys_device->info.clock_crystal_freq;
   uint64_t timestamp = radv_device->ws->query_value(radv_device->ws, RADEON_TIMESTAMP);

   return (uint64_t)(timestamp * 1000000.0 / clock_crystal_freq);
}
}

#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifdef HAVE_PERFETTO

#define CREATE_DUAL_EVENT_CALLBACK(event_name, stage)                                        \
void radv_ds_begin_##event_name(struct radv_device *device, uint64_t ts_ns, uint16_t tp_idx, \
                                const void *flush_data,                                      \
                                const struct trace_radv_begin_##event_name *payload,         \
                                const void *indirect_data)                                   \
{                                                                                            \
   const struct radv_utrace_flush_data *flush =                                              \
      (const struct radv_utrace_flush_data *)flush_data;                                     \
   simple_mtx_lock(&device->ds.perfetto_lock);                                               \
   ac_ds_begin_stage(&flush->queue->ds_queue.stages[stage], &device->ds, ts_ns, payload,     \
                     (void *)&trace_payload_as_extra_radv_begin_##event_name);               \
   simple_mtx_unlock(&device->ds.perfetto_lock);                                             \
   (void)indirect_data;                                                                      \
}                                                                                            \
                                                                                             \
void radv_ds_end_##event_name(struct radv_device *device, uint64_t ts_ns, uint16_t tp_idx,   \
                              const void *flush_data,                                        \
                              const struct trace_radv_end_##event_name *payload,             \
                              const void *indirect_data)                                     \
{                                                                                            \
   const struct radv_utrace_flush_data *flush =                                              \
      (const struct radv_utrace_flush_data *)flush_data;                                     \
   simple_mtx_lock(&device->ds.perfetto_lock);                                               \
   ac_ds_end_stage(&flush->queue->ds_queue.stages[stage], &device->ds, ts_ns,                \
                   flush->submission_id, NULL, NULL, getpid(), radv_queue_stage_names,       \
                   radv_gpu_timestamp_ns);                                                   \
   simple_mtx_unlock(&device->ds.perfetto_lock);                                             \
   (void)payload;                                                                            \
   (void)indirect_data;                                                                      \
}                                                                                            \

#define CREATE_EVENT(event_name, stage_suffix) \
   CREATE_DUAL_EVENT_CALLBACK(event_name, RADV_DS_QUEUE_STAGE_##stage_suffix)
RADV_EVENT_LIST(CREATE_EVENT)

uint64_t radv_ds_begin_submit(void)
{
   return ac_ds_boot_time_ns();
}

void radv_ds_end_submit(struct ac_ds_queue *queue, uint64_t start_ts)
{
   ac_ds_end_submit(queue, start_ts, radv_queue_stage_names, radv_gpu_timestamp_ns);
}

#endif

static void radv_driver_ds_init_once(void)
{
#if defined(HAVE_PERFETTO) && defined(RADV_U_TRACE)
#if DETECT_OS_ANDROID
   ac_ds_register("gpu.renderstages");
#else
   ac_ds_register("gpu.renderstages.amdradv");
#endif
#endif
}

static once_flag radv_driver_ds_once_flag = ONCE_FLAG_INIT;

void radv_driver_ds_init(void)
{
   call_once(&radv_driver_ds_once_flag, radv_driver_ds_init_once);
}

#ifdef __cplusplus
}
#endif
