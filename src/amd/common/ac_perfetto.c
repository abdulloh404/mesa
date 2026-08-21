/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_perfetto.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "ac_gpu_info.h"
#include "util/hash_table.h"
#include "util/macros.h"
#include "util/u_atomic.h"

static uint64_t iid;

static uint32_t
ac_ds_get_gpu_id(const struct radeon_info *info)
{
   char buf[64];
   snprintf(buf, sizeof(buf), "%" PRIu32 ":%" PRIu32 ":%" PRIu32 ":%" PRIu32 ":%" PRIu32,
            info->pci.domain, info->pci.bus, info->pci.dev, info->pci.func, info->pci_id);

   return _mesa_hash_string(buf);
}

static uint32_t
ac_ds_get_clock_id(uint32_t gpu_id)
{
   char buf[40];
   snprintf(buf, sizeof(buf), "org.freedesktop.mesa.amd.gpu%" PRIu32, gpu_id);

   return _mesa_hash_string(buf) | 0x80000000;
}

static uint64_t
ac_ds_get_iid(void)
{
   return p_atomic_inc_return(&iid);
}

void
ac_ds_device_init(struct ac_ds_device *device, const struct radeon_info *info,
                  enum ac_ds_api api, struct u_trace_context *trace_context)
{
   device->info = info;
   device->api = api;
   device->gpu_id = ac_ds_get_gpu_id(info);
   device->gpu_clock_id = ac_ds_get_clock_id(device->gpu_id);
   device->sync_gpu_ts = 0;
   device->next_clock_sync_ns = 0;
   device->iid = ac_ds_get_iid();
   device->event_id = 0;
   simple_mtx_init(&device->perfetto_lock, mtx_plain);
   list_inithead(&device->queues);
   device->trace_context = trace_context;
}

void
ac_ds_device_fini(struct ac_ds_device *device)
{
   simple_mtx_destroy(&device->perfetto_lock);
}

void
ac_ds_queue_init(struct ac_ds_device *device, struct ac_ds_queue *queue,
                 struct ac_ds_stage *stages, uint32_t stage_count,
                 const char *fmt_name, ...)
{
   va_list ap;

   queue->device = device;
   queue->submission_id = 0;
   queue->stages = stages;
   queue->stage_count = stage_count;

   va_start(ap, fmt_name);
   vsnprintf(queue->name, sizeof(queue->name), fmt_name, ap);
   va_end(ap);

   memset(stages, 0, sizeof(*stages) * stage_count);
   for (uint32_t i = 0; i < stage_count; i++) {
      stages[i].queue_iid = ac_ds_get_iid();
      stages[i].stage_iid = ac_ds_get_iid();
   }

   list_add(&queue->link, &device->queues);
}

#ifdef HAVE_PERFETTO

void
ac_ds_begin_stage(struct ac_ds_stage *stage, struct ac_ds_device *device,
                  uint64_t ts_ns, const void *payload, void *payload_fn)
{
   uint32_t level = stage->level++;

   if (level >= ARRAY_SIZE(stage->start_ns))
      return;

   stage->start_ns[level] = device->sync_gpu_ts ? ts_ns : 0;
   stage->payload[level] = payload;
   stage->payload_fn[level] = payload_fn;
}

#endif
