/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_PERFETTO_H
#define AC_PERFETTO_H

#include <stdbool.h>
#include <stdint.h>

#include "util/list.h"
#include "util/perf/u_trace.h"
#include "util/simple_mtx.h"

struct radeon_info;

#ifdef __cplusplus
extern "C" {
#endif

/* Perfetto collects TracePackets from the application and/or drivers. It is the root object of a
 * Perfetto trace. A Perfetto trace is a linear sequence of TracePackets.
 * TracePackets contains timestamp and timestamp_clock_id along with lots of other data
 * like gpu_counter_event and gpu_render_stage_event.
 * gpu_render_stage_event contains data such as event_id, duration, gpu_id, stage_iid, context etc.
 * So a render stage can be named as "draw" which will collect start timestamp and end timestamp
 * along with other payload data of each draw call from OpenGL or Vulkan.
 */

enum ac_ds_api {
   AC_DS_API_OPENGL,
   AC_DS_API_VULKAN,
};

struct ac_ds_device {
   const struct radeon_info *info;

   /* API of this device */
   enum ac_ds_api api;

   /* GPU identifier domain:bus:device:func:pci_id */
   uint32_t gpu_id;

   /* Clock identifier for this device. */
   uint32_t gpu_clock_id;

   /* The timestamp at the point where we first emitted the clock_sync..
    * this  will be a *later* timestamp that the first GPU traces (since
    * we capture the first clock_sync from the CPU *after* the first GPU
    * tracepoints happen).  To avoid confusing perfetto we need to drop
    * the GPU traces with timestamps before this.
    */
   uint64_t sync_gpu_ts;

   /* Next timestamp after which we should resend a clock correlation. */
   uint64_t next_clock_sync_ns;

   /* Unique perfetto identifier for the context */
   uint64_t iid;

   /* Event ID generator (manipulate only inside the trace callback). */
   uint64_t event_id;

   /* Held by render-stage callbacks while updating device state. */
   simple_mtx_t perfetto_lock;

   /* List of ac_ds_queue */
   struct list_head queues;

   /* Driver u_trace context this device reports through. */
   struct u_trace_context *trace_context;
};

#define AC_DS_MAX_LEVELS 5

struct ac_ds_stage {
   /* Unique hw_queue IID */
   uint64_t queue_iid;

   /* Unique stage IID */
   uint64_t stage_iid;

   /* Start timestamp of the last work element. We have an array indexed by
    * level so that we can track multi levels of events (like
    * primary/secondary command buffers).
    */
   uint64_t start_ns[AC_DS_MAX_LEVELS];

   /* Payload saved at begin and used if end does not pass one. */
   const void *payload[AC_DS_MAX_LEVELS];
   void *payload_fn[AC_DS_MAX_LEVELS];

   /* Current number of valid elements in start_ns */
   uint32_t level;
};

struct ac_ds_queue {
   struct list_head link;

   /* Device this queue belongs to */
   struct ac_ds_device *device;

   /* Unique name of the queue */
   char name[80];

   /* Counter incremented on each ac_ds_end_submit() call */
   uint64_t submission_id;

   /* Driver-owned stage array. stage_count is its length. */
   struct ac_ds_stage *stages;
   uint32_t stage_count;
};

void ac_ds_device_init(struct ac_ds_device *device, const struct radeon_info *info,
                       enum ac_ds_api api, struct u_trace_context *trace_context);
void ac_ds_device_fini(struct ac_ds_device *device);
void ac_ds_queue_init(struct ac_ds_device *device, struct ac_ds_queue *queue,
                      struct ac_ds_stage *stages, uint32_t stage_count,
                      const char *fmt_name, ...);

#ifdef HAVE_PERFETTO
typedef uint64_t (*ac_ds_gpu_timestamp_ns_fn)(struct ac_ds_device *device);

void ac_ds_register(const char *name);
uint64_t ac_ds_boot_time_ns(void);

void ac_ds_begin_stage(struct ac_ds_stage *stage, struct ac_ds_device *device,
                       uint64_t ts_ns, const void *payload, void *payload_fn);
void ac_ds_end_stage(struct ac_ds_stage *stage, struct ac_ds_device *device,
                     uint64_t ts_ns, uint64_t submission_id,
                     const void *payload, void *payload_fn, int32_t pid,
                     const char *const *stage_names,
                     ac_ds_gpu_timestamp_ns_fn gpu_timestamp_ns);
void ac_ds_end_submit(struct ac_ds_queue *queue, uint64_t start_ts,
                      const char *const *stage_names,
                      ac_ds_gpu_timestamp_ns_fn gpu_timestamp_ns);
#endif

#ifdef __cplusplus
}
#endif

#endif /* AC_PERFETTO_H */
