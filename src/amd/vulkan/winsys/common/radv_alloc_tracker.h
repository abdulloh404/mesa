/*
 * Copyright (C) 2016 Red Hat.
 * Copyright (C) 2016 Bas Nieuwenhuizen
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_ALLOC_TRACKER_H
#define RADV_ALLOC_TRACKER_H

#include <stdalign.h>
#include <stdint.h>

/* Backend identity keeps DRM cookies and WDDM adapter LUIDs in separate
 * namespaces, including when both winsys backends are built into one driver.
 */
enum radv_alloc_tracker_backend {
   RADV_ALLOC_TRACKER_AMDGPU,
};

struct radv_alloc_tracker_key {
   uint64_t backend;
   uint64_t id;
};

/**
 * Process-global per-GPU allocation tracker.
 *
 * Tracks userspace BO allocation counters across all winsys instances for
 * the same GPU within this process. This ensures VK_EXT_memory_budget
 * reports correct process-wide usage even with multiple VkInstance objects.
 */
struct radv_alloc_tracker {
   struct radv_alloc_tracker_key key;
   alignas(8) uint64_t allocated_vram;
   alignas(8) uint64_t allocated_vram_vis;
   alignas(8) uint64_t allocated_gtt;
   uint32_t refcount;
};

struct radv_alloc_tracker *radv_alloc_tracker_acquire(enum radv_alloc_tracker_backend backend,
                                                      uint64_t id);
void radv_alloc_tracker_release(struct radv_alloc_tracker *tracker);

#endif
