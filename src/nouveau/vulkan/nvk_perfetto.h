/*
 * Copyright 2026 Valve Corp.
 * SPDX-License-Identifier: MIT
 */
#ifndef NVK_PERFETTO_H
#define NVK_PERFETTO_H

#include <stdint.h>
#include <vulkan/vulkan_core.h>

#ifdef __cplusplus
extern "C" {
#endif

struct nvk_device;
struct vk_sync;
struct vk_object_base;

/* 1 graphics + up to 2 transfer queues */
#define NVK_UTRACE_PERFETTO_QUEUE_COUNT 3
#define NVK_UTRACE_PERFETTO_STACK_DEPTH 16

/* Per-submit flush data.  Defined here (not in nvk_utrace.h) so the C++
 * perfetto data source can read queue_id without pulling in nvk_device.h.
 * struct vk_sync is only ever used by pointer, so a forward decl is enough.
 */
struct nvk_utrace_flush_data {
   /* The queue utrace timeline sync. Used to synchronize between GPU timestamp
    * writes and event processing. Non-NULL means that read_ts has to wait for
    * wait_value before reading timestamps. Cleared to NULL once the wait has
    * been performed so that subsequent reads skip the wait.
    */
   struct vk_sync *sync;
   uint64_t wait_value;
   uint32_t queue_id;
};

enum nvk_utrace_perfetto_stage {
   NVK_UTRACE_PERFETTO_STAGE_CMDBUF,
   NVK_UTRACE_PERFETTO_STAGE_RENDER,
   NVK_UTRACE_PERFETTO_STAGE_DRAW,
   NVK_UTRACE_PERFETTO_STAGE_DISPATCH,
   NVK_UTRACE_PERFETTO_STAGE_CLEAR,
   NVK_UTRACE_PERFETTO_STAGE_COPY,
   NVK_UTRACE_PERFETTO_STAGE_BLIT,
   NVK_UTRACE_PERFETTO_STAGE_RESOLVE,
   NVK_UTRACE_PERFETTO_STAGE_STATE,
   NVK_UTRACE_PERFETTO_STAGE_COUNT,
};

struct nvk_utrace_perfetto_event {
   enum nvk_utrace_perfetto_stage stage;
   uint64_t begin_ns;
   void *payload;
   void *replay;
};

struct nvk_utrace_perfetto_queue {
   struct nvk_utrace_perfetto_event stack[NVK_UTRACE_PERFETTO_STACK_DEPTH];
   uint32_t stack_depth;
};

struct nvk_utrace_perfetto {
   uint32_t gpu_clock_id;
   uint64_t device_id;

   uint64_t queue_iids[NVK_UTRACE_PERFETTO_QUEUE_COUNT];
   uint64_t stage_iids[NVK_UTRACE_PERFETTO_STAGE_COUNT];

   uint64_t next_clock_snapshot;
   uint64_t event_id;
   uint64_t base_ts_ns;
   struct nvk_utrace_perfetto_queue queues[NVK_UTRACE_PERFETTO_QUEUE_COUNT];
};

#ifdef HAVE_PERFETTO
void nvk_utrace_perfetto_init(struct nvk_device *dev, uint32_t queue_count);

/* Narrow C-ABI accessors implemented in nvk_utrace.c so the C++ data source
 * never has to include nvk_device.h / nvkmd.h.
 */
struct nvk_utrace_perfetto *nvk_utrace_perfetto_state(struct nvk_device *dev);
uint64_t nvk_utrace_gpu_timestamp_ns(struct nvk_device *dev);

void nvk_utrace_perfetto_set_debug_utils_object_name(
   struct nvk_device *dev, const VkDebugUtilsObjectNameInfoEXT *pNameInfo);
void nvk_utrace_perfetto_refresh_debug_utils_object_name(
   struct nvk_device *dev, const struct vk_object_base *object);
#else
static inline void
nvk_utrace_perfetto_init(struct nvk_device *dev, uint32_t queue_count) { }
static inline void nvk_utrace_perfetto_set_debug_utils_object_name(
   struct nvk_device *dev, const VkDebugUtilsObjectNameInfoEXT *pNameInfo) { }
static inline void nvk_utrace_perfetto_refresh_debug_utils_object_name(
   struct nvk_device *dev, const struct vk_object_base *object) { }
#endif

#ifdef __cplusplus
}
#endif
#endif /* NVK_PERFETTO_H */
