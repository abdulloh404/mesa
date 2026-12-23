/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 * SPDX-License-Identifier: MIT
 *
 * based in part on anv driver which is:
 * Copyright © 2015 Intel Corporation
 */

#ifndef TU_SUBALLOC_H
#define TU_SUBALLOC_H

#include "tu_common.h"

#include "tu_knl.h"

/** Upper bound of the recycle cache any suballocator may be given. */
#define TU_SUBALLOC_MAX_CACHED 16

/* externally-synchronized BO suballocator. */
struct tu_suballocator
{
   struct tu_device *dev;

   uint32_t default_size;
   enum tu_bo_alloc_flags flags;

   /** Current BO we're suballocating out of. */
   struct tu_bo *bo;
   uint32_t next_offset;

   /**
    * BOs cached for recycling as the next suballoc->bo, instead of having to
    * allocate one.  Upstream keeps exactly one (max_cached_bo == 1); a wider
    * cache trades retained BOs for the allocation that a workload churns
    * through, see tu_bo_suballocator_set_cache().
    */
   struct tu_bo *cached_bo[TU_SUBALLOC_MAX_CACHED];
   uint32_t num_cached_bo;

   /** Sum of cached_bo[]->size, in bytes. */
   uint32_t cached_bo_size;

   /** Recycling budget: cached BOs, and their total size in bytes. */
   uint32_t max_cached_bo;
   uint32_t max_cached_size;

   const char *name;
};

struct tu_suballoc_bo
{
   struct tu_bo *bo;
   uint64_t iova;
   uint32_t size; /* bytes */
};

void
tu_bo_suballocator_init(struct tu_suballocator *suballoc,
                        struct tu_device *dev,
                        uint32_t default_size,
                        enum tu_bo_alloc_flags flags,
                        const char *name);
void
tu_bo_suballocator_set_cache(struct tu_suballocator *suballoc,
                             uint32_t max_cached_bo, uint32_t max_cached_size);
void
tu_bo_suballocator_finish(struct tu_suballocator *suballoc);

VkResult
tu_suballoc_bo_alloc(struct tu_suballoc_bo *suballoc_bo, struct tu_suballocator *suballoc,
                     uint32_t size, uint32_t alignment);

void *
tu_suballoc_bo_map(struct tu_suballoc_bo *bo);

void
tu_suballoc_bo_free(struct tu_suballocator *suballoc, struct tu_suballoc_bo *bo);

#endif /* TU_SUBALLOC_H */
