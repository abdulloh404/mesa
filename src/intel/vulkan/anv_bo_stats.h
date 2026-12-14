/* Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "anv_private.h"

/* BO memory statistics, enabled with ANV_DEBUG=bo-stats.
 *
 * Tracks the BOs allocated by the device and writes them as CSV, into a new
 * "[<ANV_BO_STATS_PREFIX>.]anv-bo-stats[-<n>].csv" file in
 * ANV_BO_STATS_OUTPUT_DIR (existing files are never modified) :
 *
 *    - a timestamp (CLOCK_MONOTONIC, in nanoseconds)
 *
 *    - the bytes of BOs not allocated for a BO suballocator, in device
 *      memory
 *
 *    - the bytes of BOs not allocated for a BO suballocator, in system
 *      memory
 *
 *    - for each anv_bo_heap bucket, the bytes of live suballocated BOs, the
 *      bytes of the ANV_BO_ALLOC_HEAP parent BOs they're carved out of and
 *      the usage of the parent BOs (suballocated bytes over parent bytes,
 *      in %)
 */

const char *anv_bo_heap_name(enum anv_bo_heap heap);

bool anv_bo_stats_init(struct anv_device *device);
void anv_bo_stats_finish(struct anv_device *device);

void anv_bo_stats_record_bo(struct anv_device *device,
                            const struct anv_bo *bo, bool alloc);
void anv_bo_stats_record_heap(struct anv_device *device,
                              enum anv_bo_heap heap, bool parent,
                              int64_t count, int64_t size);

/* A BO got created/imported (not called for suballocated BOs) */
static inline void
anv_bo_stats_bo_alloc(struct anv_device *device, const struct anv_bo *bo)
{
   if (unlikely(device->bo_stats != NULL))
      anv_bo_stats_record_bo(device, bo, true);
}

/* A BO got destroyed (not called for suballocated BOs) */
static inline void
anv_bo_stats_bo_free(struct anv_device *device, const struct anv_bo *bo)
{
   if (unlikely(device->bo_stats != NULL))
      anv_bo_stats_record_bo(device, bo, false);
}

/* A suballocator created a parent BO for a heap bucket */
static inline void
anv_bo_stats_heap_parent_alloc(struct anv_device *device,
                               enum anv_bo_heap heap, uint64_t size)
{
   if (unlikely(device->bo_stats != NULL))
      anv_bo_stats_record_heap(device, heap, true, 1, size);
}

/* A suballocator released a parent BO of a heap bucket */
static inline void
anv_bo_stats_heap_parent_free(struct anv_device *device,
                              enum anv_bo_heap heap, uint64_t size)
{
   if (unlikely(device->bo_stats != NULL))
      anv_bo_stats_record_heap(device, heap, true, -1, -(int64_t)size);
}

/* A suballocator handed out a BO of size bytes from a heap bucket */
static inline void
anv_bo_stats_heap_alloc(struct anv_device *device,
                        enum anv_bo_heap heap, uint64_t size)
{
   if (unlikely(device->bo_stats != NULL))
      anv_bo_stats_record_heap(device, heap, false, 1, size);
}

/* A suballocated BO of size bytes got freed */
static inline void
anv_bo_stats_heap_free(struct anv_device *device,
                       enum anv_bo_heap heap, uint64_t size)
{
   if (unlikely(device->bo_stats != NULL))
      anv_bo_stats_record_heap(device, heap, false, -1, -(int64_t)size);
}
