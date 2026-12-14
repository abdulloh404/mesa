/*
 * Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include <stdlib.h>

#include "anv_bo_heap.h"
#include "test_common.h"
#include "util/u_math.h"

/* Must match anv_bo_heap.c */
#define BLOCK_SIZE     (4ull * 1024 * 1024)
#define MAX_ALLOC_SIZE (1ull * 1024 * 1024)

/*
 * Mocks for the parent BO allocations (anv_device_alloc_bo() &
 * anv_device_release_bo() are wrapped at link time). Parent BOs get a 2MB
 * aligned GPU address like on Gfx11+, with a gap between them so that BOs
 * suballocated from different parents can't look contiguous.
 */
static struct {
   uint64_t next_addr;
   unsigned creates;
   unsigned releases;
   bool fail;
} mock;

VkResult
__wrap_anv_device_alloc_bo(struct anv_device *device,
                           const char *name,
                           const uint64_t size,
                           enum anv_bo_alloc_flags alloc_flags,
                           uint64_t explicit_address,
                           struct anv_bo **bo_out);

VkResult
__wrap_anv_device_alloc_bo(struct anv_device *device,
                           const char *name,
                           const uint64_t size,
                           enum anv_bo_alloc_flags alloc_flags,
                           uint64_t explicit_address,
                           struct anv_bo **bo_out)
{
   if (mock.fail)
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;

   struct anv_bo *bo = calloc(1, sizeof(*bo));
   ASSERT(bo != NULL);
   ASSERT(alloc_flags & ANV_BO_ALLOC_HEAP);

   mock.next_addr = align64(mock.next_addr, 2 * 1024 * 1024);
   bo->name = name;
   bo->gem_handle = 1 + mock.creates;
   bo->refcount = 1;
   bo->offset = intel_canonical_address(device->info, mock.next_addr);
   bo->size = bo->actual_size = size;
   bo->alloc_flags = alloc_flags;
   mock.next_addr += size + 2 * 1024 * 1024;
   mock.creates++;

   *bo_out = bo;
   return VK_SUCCESS;
}

void
__wrap_anv_device_release_bo(struct anv_device *device, struct anv_bo *bo);

void
__wrap_anv_device_release_bo(struct anv_device *device, struct anv_bo *bo)
{
   mock.releases++;
   free(bo);
}

struct test_device {
   struct anv_instance instance;
   struct anv_physical_device physical_device;
   struct anv_device device;
};

static void
test_device_init(struct test_device *t)
{
   memset(t, 0, sizeof(*t));
   memset(&mock, 0, sizeof(mock));
   mock.next_addr = 1ull << 32;

   t->physical_device.instance = &t->instance;
   test_device_info_init(&t->physical_device.info);
   t->physical_device.info.has_mmap_offset = true;
   t->physical_device.info.has_partial_mmap_offset = true;

   t->device.vk.base.device = &t->device.vk;
   t->device.vk.alloc = *vk_default_allocator();
   anv_device_set_physical(&t->device, &t->physical_device);
   t->device.kmd_backend = anv_kmd_backend_get(INTEL_KMD_TYPE_STUB);

   /* The heap is only used with ANV_DEBUG=bo-heap */
   anv_debug |= ANV_DEBUG_BO_HEAP;

   ASSERT(anv_bo_heap_init(&t->device));
   ASSERT(t->device.bo_heaps != NULL);
}

static void
test_device_finish(struct test_device *t)
{
   anv_bo_heap_deinit(&t->device);

   /* Every parent BO got released */
   ASSERT(mock.creates == mock.releases);
}

static uint64_t
bo_addr(struct anv_device *device, const struct anv_bo *bo)
{
   return intel_uncanonical_address(device->info, bo->offset);
}

/* Offset of a suballocated BO in its parent */
static uint64_t
bo_offset(struct anv_device *device, const struct anv_bo *bo)
{
   return bo_addr(device, bo) - bo_addr(device, bo->parent);
}

static struct anv_bo *
alloc(struct test_device *t, uint64_t size, uint32_t alignment)
{
   struct anv_bo *bo = anv_bo_heap_alloc(&t->device, "test", size, alignment,
                                         0 /* alloc_flags */);
   ASSERT(bo != NULL);
   if (bo == NULL)
      return NULL;

   ASSERT(bo->refcount == 1);
   ASSERT(bo->size == size);
   ASSERT(bo->actual_size >= size);
   ASSERT(bo->from_bo_heap);
   ASSERT(bo->parent != NULL);
   ASSERT(bo->gem_handle == bo->parent->gem_handle);
   ASSERT((bo_addr(&t->device, bo) & (alignment - 1)) == 0);
   ASSERT(bo_offset(&t->device, bo) + bo->actual_size <= bo->parent->size);

   return bo;
}

void anv_bo_heap_alignment_test(void);

void
anv_bo_heap_alignment_test(void)
{
   struct test_device t;
   test_device_init(&t);

   static const uint32_t alignments[] = {
      1, 64, 256, 4096, 64 * 1024, 1024 * 1024,
   };
   static const uint64_t sizes[] = {
      1, 100, 4096, 5000, 64 * 1024 + 1, 300 * 1024,
   };

   struct anv_bo *bos[ARRAY_SIZE(alignments) * ARRAY_SIZE(sizes)];
   unsigned n = 0;
   for (unsigned a = 0; a < ARRAY_SIZE(alignments); a++) {
      for (unsigned s = 0; s < ARRAY_SIZE(sizes); s++)
         bos[n++] = alloc(&t, sizes[s], alignments[a]);
   }

   for (unsigned i = 0; i < n; i++)
      anv_bo_heap_free(&t.device, bos[i]);

   /* Everything is free, only one empty block is kept */
   ASSERT(mock.creates - mock.releases == 1);

   /* Too large for the heap */
   ASSERT(anv_bo_heap_alloc(&t.device, "test", MAX_ALLOC_SIZE + 1, 4096, 0) == NULL);
   ASSERT(anv_bo_heap_alloc(&t.device, "test", 4096, 2 * MAX_ALLOC_SIZE, 0) == NULL);

   test_device_finish(&t);
}

void anv_bo_heap_best_fit_test(void);

void
anv_bo_heap_best_fit_test(void)
{
   struct test_device t;
   test_device_init(&t);

   /* Free ranges of decreasing size in address order (32KB, 16KB, 8KB and
    * 4KB, separated by allocated 256B), followed by the free remainder of
    * the block. The best fit for each allocation below is never the first
    * range large enough in address order.
    */
   static const uint64_t hole_sizes[] = {
      32 * 1024, 16 * 1024, 8 * 1024, 4 * 1024,
   };
   struct anv_bo *holes[ARRAY_SIZE(hole_sizes)];
   struct anv_bo *seps[ARRAY_SIZE(hole_sizes) + 1];
   uint64_t hole_offsets[ARRAY_SIZE(hole_sizes)];

   seps[0] = alloc(&t, 256, 256);
   for (unsigned i = 0; i < ARRAY_SIZE(hole_sizes); i++) {
      holes[i] = alloc(&t, hole_sizes[i], 256);
      hole_offsets[i] = bo_offset(&t.device, holes[i]);
      seps[i + 1] = alloc(&t, 256, 256);
   }
   ASSERT(mock.creates == 1);

   for (unsigned i = 0; i < ARRAY_SIZE(hole_sizes); i++)
      anv_bo_heap_free(&t.device, holes[i]);

   /* Each allocation must land in the smallest free range that fits */
   static const struct {
      uint64_t size;
      unsigned hole;
   } allocs[] = {
      { 4 * 1024,  3 },
      { 6 * 1024,  2 },
      { 10 * 1024, 1 },
      { 20 * 1024, 0 },
   };
   struct anv_bo *bos[ARRAY_SIZE(allocs)];
   for (unsigned i = 0; i < ARRAY_SIZE(allocs); i++) {
      bos[i] = alloc(&t, allocs[i].size, 256);
      ASSERT(bos[i]->parent == seps[0]->parent);
      ASSERT(bo_offset(&t.device, bos[i]) == hole_offsets[allocs[i].hole]);
   }
   ASSERT(mock.creates == 1);

   for (unsigned i = 0; i < ARRAY_SIZE(allocs); i++)
      anv_bo_heap_free(&t.device, bos[i]);
   for (unsigned i = 0; i < ARRAY_SIZE(seps); i++)
      anv_bo_heap_free(&t.device, seps[i]);

   test_device_finish(&t);
}

void anv_bo_heap_coalesce_test(void);

void
anv_bo_heap_coalesce_test(void)
{
   struct test_device t;
   test_device_init(&t);

   /* Fill a block with 8 x 512KB */
   const uint64_t size = BLOCK_SIZE / 8;
   struct anv_bo *bos[8];
   for (unsigned i = 0; i < 8; i++) {
      bos[i] = alloc(&t, size, 256);
      ASSERT(bo_offset(&t.device, bos[i]) == i * size);
   }
   ASSERT(mock.creates == 1);

   /* Free 2 neighbours, they must be merged into a single 1MB range */
   anv_bo_heap_free(&t.device, bos[2]);
   anv_bo_heap_free(&t.device, bos[3]);
   struct anv_bo *merged = alloc(&t, 2 * size, 256);
   ASSERT(merged->parent == bos[0]->parent);
   ASSERT(bo_offset(&t.device, merged) == 2 * size);
   ASSERT(mock.creates == 1);

   /* The block is full again, the next allocation needs a new one */
   struct anv_bo *other = alloc(&t, 256, 256);
   struct anv_bo *second_block = other->parent;
   ASSERT(second_block != bos[0]->parent);
   ASSERT(mock.creates == 2);

   /* The second block becomes empty, it's kept */
   anv_bo_heap_free(&t.device, other);
   ASSERT(mock.releases == 0);

   /* Free the first block in an order that exercises merging with the
    * previous, the next and both neighbours. Once it's empty, it's released
    * since an empty block is already kept (which in debug builds also
    * asserts that its free ranges got merged back into a single one).
    */
   static const unsigned order[] = { 0, 1, 7, 5, 6, 4 };
   for (unsigned i = 0; i < ARRAY_SIZE(order); i++)
      anv_bo_heap_free(&t.device, bos[order[i]]);
   ASSERT(mock.releases == 0);
   anv_bo_heap_free(&t.device, merged);
   ASSERT(mock.releases == 1);

   /* The kept block serves new allocations */
   struct anv_bo *x = alloc(&t, MAX_ALLOC_SIZE, MAX_ALLOC_SIZE);
   ASSERT(x->parent == second_block);
   ASSERT(mock.creates == 2);
   anv_bo_heap_free(&t.device, x);

   test_device_finish(&t);
}

void anv_bo_heap_aligned_fallback_test(void);

void
anv_bo_heap_aligned_fallback_test(void)
{
   struct test_device t;
   test_device_init(&t);

   /* Create a lot of 8KB free ranges that can't hold a 64KB aligned 4KB
    * allocation : alternate 8KB holes with 256B separators, skipping the
    * holes that would contain a 64KB boundary with enough room after it.
    */
   struct anv_bo *pad = alloc(&t, 256, 256);
   struct anv_bo *holes[32], *seps[96];
   unsigned n_holes = 0, n_seps = 0;
   while (n_holes < ARRAY_SIZE(holes) && n_seps + 2 <= ARRAY_SIZE(seps)) {
      struct anv_bo *hole = alloc(&t, 8 * 1024, 256);
      const uint64_t start = bo_offset(&t.device, hole);
      const uint64_t aligned = align64(start, 64 * 1024);
      if (aligned + 4096 <= start + 8 * 1024)
         seps[n_seps++] = hole; /* keep it allocated */
      else
         holes[n_holes++] = hole;
      seps[n_seps++] = alloc(&t, 256, 256);
   }
   ASSERT(n_holes > 8);
   for (unsigned i = 0; i < n_holes; i++)
      anv_bo_heap_free(&t.device, holes[i]);
   ASSERT(mock.creates == 1);

   /* More unsuitable candidates than the search walks through, the
    * allocation must still come from the free remainder of the same block.
    */
   struct anv_bo *bo = alloc(&t, 4096, 64 * 1024);
   ASSERT(bo->parent == pad->parent);
   ASSERT(mock.creates == 1);

   anv_bo_heap_free(&t.device, bo);
   anv_bo_heap_free(&t.device, pad);
   for (unsigned i = 0; i < n_seps; i++)
      anv_bo_heap_free(&t.device, seps[i]);

   test_device_finish(&t);
}

void anv_bo_heap_parent_alloc_failure_test(void);

void
anv_bo_heap_parent_alloc_failure_test(void)
{
   struct test_device t;
   test_device_init(&t);

   mock.fail = true;
   ASSERT(anv_bo_heap_alloc(&t.device, "test", 4096, 4096, 0) == NULL);
   ASSERT(mock.creates == 0);

   /* The heap is still usable */
   mock.fail = false;
   struct anv_bo *bo = alloc(&t, 4096, 4096);
   ASSERT(mock.creates == 1);
   anv_bo_heap_free(&t.device, bo);

   test_device_finish(&t);
}

static const struct intel_device_info *cmp_devinfo;

static int
cmp_bo_addr(const void *_a, const void *_b)
{
   const struct anv_bo *a = *(const struct anv_bo **)_a;
   const struct anv_bo *b = *(const struct anv_bo **)_b;
   const uint64_t a_addr = intel_uncanonical_address(cmp_devinfo, a->offset);
   const uint64_t b_addr = intel_uncanonical_address(cmp_devinfo, b->offset);
   return a_addr < b_addr ? -1 : a_addr > b_addr;
}

void anv_bo_heap_random_test(void);

void
anv_bo_heap_random_test(void)
{
   struct test_device t;
   test_device_init(&t);

   enum { MAX_LIVE = 512 };
   struct anv_bo *live[MAX_LIVE], *sorted[MAX_LIVE];
   unsigned n_live = 0;

   cmp_devinfo = t.device.info;
   srand(42);
   for (unsigned iter = 0; iter < 20000; iter++) {
      if (n_live == 0 || (n_live < MAX_LIVE && rand() % 100 < 55)) {
         const int r = rand() % 100;
         const uint64_t size =
            r < 60 ? 1 + rand() % 4096 :
            r < 90 ? 4096 + rand() % (60 * 1024) :
                     64 * 1024 + rand() % (MAX_ALLOC_SIZE - 64 * 1024);
         uint32_t alignment =
            size >= 64 * 1024 ? 64 * 1024 : size >= 4096 ? 4096 : 64;
         if (rand() % 50 == 0)
            alignment = 64 * 1024;
         live[n_live++] = alloc(&t, size, alignment);
      } else {
         const unsigned i = rand() % n_live;
         anv_bo_heap_free(&t.device, live[i]);
         live[i] = live[--n_live];
      }

      if (iter % 1000 == 0) {
         memcpy(sorted, live, n_live * sizeof(*sorted));
         qsort(sorted, n_live, sizeof(*sorted), cmp_bo_addr);
         for (unsigned i = 1; i < n_live; i++) {
            ASSERT(bo_addr(&t.device, sorted[i - 1]) + sorted[i - 1]->actual_size <=
                   bo_addr(&t.device, sorted[i]));
         }
      }
   }

   while (n_live > 0)
      anv_bo_heap_free(&t.device, live[--n_live]);

   /* Everything is free, at most one empty block per heap is kept and all
    * allocations come from the same heap here.
    */
   ASSERT(mock.creates - mock.releases == 1);

   test_device_finish(&t);
}
