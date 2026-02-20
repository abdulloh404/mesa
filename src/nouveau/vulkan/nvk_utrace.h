/*
 * Copyright 2026 Valve Corp.
 * SPDX-License-Identifier: MIT
 */

#ifndef NVK_UTRACE_H
#define NVK_UTRACE_H

#include "nvk_device.h"

#include "util/perf/u_trace.h"

/* Flags used to mark the end of a stage and that we should fence on prior
 * writes to ensure we are measuring timestamps correctly.
 */
enum nvk_utrace_tp_flag {
   NVK_UTRACE_TP_FLAG_3D_WFI = BITFIELD_BIT(0),
   NVK_UTRACE_TP_FLAG_COMPUTE_WFI = BITFIELD_BIT(1),
   NVK_UTRACE_TP_FLAG_COPY_WFI = BITFIELD_BIT(2),
};
struct nvk_utrace_buf {
   uint64_t addr;
   uint64_t size;
   void *map;
};

struct nvk_utrace_flush_data {
   /* The queue utrace timeline sync. Used to synchronize between GPU timestamp
    * writes and event processing. Non-NULL means that read_ts has to wait for
    * wait_value before reading timestamps. Cleared to NULL once the wait has
    * been performed so that subsequent reads skip the wait.
    */
   struct vk_sync *sync;
   uint64_t wait_value;
};


void *nvk_utrace_create_buffer(struct u_trace_context *utrace_ctx,
                               uint64_t size_B);
void nvk_utrace_delete_buffer(struct u_trace_context *utrace_ctx,
                              void *buffer);

void nvk_utrace_copy_buffer(struct u_trace_context *utrace_ctx,
                            void *cmdstream, void *ts_from,
                            uint64_t from_offset_B, void *ts_to,
                            uint64_t to_offset_B, uint64_t size_B);

void nvk_utrace_context_init(struct nvk_device *dev);
void nvk_utrace_context_fini(struct nvk_device *dev);

#endif /* NVK_UTRACE_H */
