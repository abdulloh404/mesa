/* Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "anv_private.h"
#include "anv_bo_stats.h"

/* Best fit BO suballocator (ANV_DEBUG=bo-heap).
 *
 * Similar to anv_slab_bo but rather than rounding allocations to a power of
 * two entry size, allocations are carved out of large parent BOs (one set of
 * parent BOs per anv_bo_heap category) using a best fit strategy over the
 * free ranges.
 */

bool anv_bo_heap_init(struct anv_device *device);
void anv_bo_heap_deinit(struct anv_device *device);

struct anv_bo *
anv_bo_heap_alloc(struct anv_device *device, const char *name, uint64_t size,
                  uint32_t alignment, enum anv_bo_alloc_flags alloc_flags);
void anv_bo_heap_free(struct anv_device *device, struct anv_bo *bo);
