/*
 * Copyright © 2022 Google LLC
 * SPDX-License-Identifier: MIT
 */

/**
 * Suballocator for space within BOs.
 *
 * BOs are allocated at PAGE_SIZE (typically 4k) granularity, so small
 * allocations are a waste to have in their own BO.  Moreover, on DRM we track a
 * list of all BOs currently allocated and submit the whole list for validation
 * (busy tracking and implicit sync) on every submit, and that validation is a
 * non-trivial cost.  So, being able to pack multiple allocations into a BO can
 * be a significant performance win.
 *
 * The allocator tracks a current BO it is linearly allocating from, and a small
 * cache of BOs returned to the pool when all of their previous suballocations
 * have been freed, so that the next allocation reuses one instead of making a
 * new GEM object.  By default that cache holds exactly one BO.  A wider cache is
 * enabled per pool with tu_bo_suballocator_set_cache(), which is what a pool with
 * a working set larger than its default_size wants: it trades a bounded amount of
 * retained memory for the allocation cost of a BO.  Fragmentation can still be an
 * issue for default_size > PAGE_SIZE and small allocations.
 */

#include "tu_suballoc.h"

/* Initializes a BO sub-allocator using refcounts on BOs.
 */
void
tu_bo_suballocator_init(struct tu_suballocator *suballoc,
                        struct tu_device *dev,
                        uint32_t default_size,
                        enum tu_bo_alloc_flags flags,
                        const char *name)
{
   suballoc->dev = dev;
   suballoc->default_size = default_size;
   suballoc->flags = flags;
   suballoc->bo = NULL;
   suballoc->num_cached_bo = 0;
   suballoc->cached_bo_size = 0;
   suballoc->max_cached_bo = 1;
   suballoc->max_cached_size = UINT32_MAX;
   suballoc->name = name;
}

/* How many recycled BOs this pool may keep, and how large they may add up to.
 * Both bounds are needed: a pool sees requests of different sizes, and an
 * unbounded cache would turn saved allocations into retained pages.  The floors
 * keep a configured pool from doing worse than the single-slot default.
 */
void
tu_bo_suballocator_set_cache(struct tu_suballocator *suballoc,
                             uint32_t max_cached_bo, uint32_t max_cached_size)
{
   suballoc->max_cached_bo = MAX2(MIN2(max_cached_bo, TU_SUBALLOC_MAX_CACHED), 1);
   suballoc->max_cached_size = MAX2(max_cached_size, suballoc->default_size);
}

void
tu_bo_suballocator_finish(struct tu_suballocator *suballoc)
{
   if (suballoc->bo)
      tu_bo_finish(suballoc->dev, suballoc->bo);
   for (unsigned i = 0; i < suballoc->num_cached_bo; i++)
      tu_bo_finish(suballoc->dev, suballoc->cached_bo[i]);
   suballoc->num_cached_bo = 0;
   suballoc->cached_bo_size = 0;
}

VkResult
tu_suballoc_bo_alloc(struct tu_suballoc_bo *suballoc_bo,
                     struct tu_suballocator *suballoc,
                     uint32_t size, uint32_t alignment)
{
   struct tu_bo *bo = suballoc->bo;
   if (bo) {
      uint32_t offset = align(suballoc->next_offset, alignment);
      if (offset + size <= bo->size) {
         suballoc_bo->bo = tu_bo_get_ref(bo);
         suballoc_bo->iova = bo->iova + offset;
         suballoc_bo->size = size;

         suballoc->next_offset = offset + size;
         return VK_SUCCESS;
      } else {
         tu_bo_finish(suballoc->dev, bo);
         suballoc->bo = NULL;
      }
   }

   uint32_t alloc_size = MAX2(size, suballoc->default_size);

   /* Reuse the smallest recycled BO that is big enough for this request, so a
    * pool that sees requests of different sizes does not spend its large BO on a
    * small one.  A recycled BO too small for this request stays in the cache - it
    * may still fit a later one - and the budget bounds what is kept. */
   int cached = -1;
   for (unsigned i = 0; i < suballoc->num_cached_bo; i++) {
      if (suballoc->cached_bo[i]->size < alloc_size)
         continue;
      if (cached < 0 || suballoc->cached_bo[i]->size < suballoc->cached_bo[cached]->size)
         cached = i;
   }

   if (cached >= 0) {
      suballoc->bo = suballoc->cached_bo[cached];
      suballoc->cached_bo[cached] = suballoc->cached_bo[--suballoc->num_cached_bo];
      suballoc->cached_bo[suballoc->num_cached_bo] = NULL;
      suballoc->cached_bo_size -= suballoc->bo->size;
   }

   /* Allocate the new BO if we didn't have one cached. */
   if (!suballoc->bo) {
      VkResult result = tu_bo_init_new(suballoc->dev, NULL,
                                       &suballoc->bo, alloc_size,
                                       suballoc->flags, suballoc->name);
      if (result != VK_SUCCESS)
         return result;
   }

   VkResult result = tu_bo_map(suballoc->dev, suballoc->bo, NULL);
   if (result != VK_SUCCESS) {
      tu_bo_finish(suballoc->dev, suballoc->bo);
      suballoc->bo = NULL;
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   suballoc_bo->bo = tu_bo_get_ref(suballoc->bo);
   suballoc_bo->iova = suballoc_bo->bo->iova;
   suballoc_bo->size = size;
   suballoc->next_offset = size;

   return VK_SUCCESS;
}

void
tu_suballoc_bo_free(struct tu_suballocator *suballoc, struct tu_suballoc_bo *bo)
{
   if (!bo->bo)
      return;

   /* If we held the last reference to this BO, keep it for the next allocation
    * instead of freeing it, as long as the cache has room for it.
    */
   if (p_atomic_read(&bo->bo->refcnt) == 1 &&
       suballoc->num_cached_bo < suballoc->max_cached_bo &&
       suballoc->cached_bo_size + bo->bo->size <= suballoc->max_cached_size) {
      suballoc->cached_bo[suballoc->num_cached_bo++] = bo->bo;
      suballoc->cached_bo_size += bo->bo->size;
      return;
   }

   /* Otherwise, drop the refcount on it normally. */
   tu_bo_finish(suballoc->dev, bo->bo);
}

void *
tu_suballoc_bo_map(struct tu_suballoc_bo *bo)
{
   return static_cast<char *>(bo->bo->map) + (bo->iova - bo->bo->iova);
}
