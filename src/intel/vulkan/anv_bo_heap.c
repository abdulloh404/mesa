/* Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "anv_bo_heap.h"

#include "util/rb_tree.h"
#include "util/perf/cpu_trace.h"

/* Size of the parent BOs we suballocate from. A multiple of 2MB allows the
 * KMD to use THP for the backing storage.
 */
#define ANV_BO_HEAP_BLOCK_SIZE     (4ull * 1024 * 1024)

/* Largest allocation (and alignment) served by the heap, anything bigger
 * gets a dedicated BO.
 */
#define ANV_BO_HEAP_MAX_ALLOC_SIZE (1ull * 1024 * 1024)

/* Allocation granularity */
#define ANV_BO_HEAP_MIN_ALIGNMENT  (256)

/* Number of completely free blocks we keep around per heap before releasing
 * them back to the KMD.
 */
#define ANV_BO_HEAP_MAX_EMPTY_BLOCKS (1)

/* Number of free chunks (in size order) we look at for one that satisfies
 * the alignment before falling back to the smallest chunk that is
 * guaranteed to fit at any alignment. Bounds the search to O(log n).
 */
#define ANV_BO_HEAP_MAX_FIT_WALK   (8)

/* Number of unused chunk structs we keep per heap for reuse */
#define ANV_BO_HEAP_MAX_SPARE_CHUNKS (256)

struct anv_bo_heap_pool;

/** A parent BO from which chunks are suballocated */
struct anv_bo_heap_block {
   struct anv_bo_heap_pool *pool;

   /** Link in anv_bo_heap_pool::blocks */
   struct list_head link;

   /** The BO representing the entire block */
   struct anv_bo *bo;

   /** GPU address of the block (48 bits) */
   uint64_t addr;

   /** Number of bytes allocated in this block */
   uint64_t used;

   /** List of anv_bo_heap_chunk (free & allocated) ordered by offset */
   struct list_head chunks;
};

/** A range of a block, either free or allocated */
struct anv_bo_heap_chunk {
   /** BO returned to the user when the chunk is allocated */
   struct anv_bo bo;

   struct anv_bo_heap_block *block;

   /** Link in anv_bo_heap_block::chunks, or in
    * anv_bo_heap_pool::spare_chunks when unused.
    */
   struct list_head link;

   /** Node in anv_bo_heap_pool::free_tree (only valid when free) */
   struct rb_node node;

   /** Offset of the chunk within the block */
   uint64_t offset;

   /** Size of the chunk */
   uint64_t size;

   bool free;
};

/** Suballocator for one anv_bo_heap category */
struct anv_bo_heap_pool {
   simple_mtx_t mutex;

   /** Device allocator, for the bookkeeping structures */
   const VkAllocationCallbacks *alloc;

   enum anv_bo_heap heap;

   /** List of anv_bo_heap_block */
   struct list_head blocks;

   uint32_t n_empty_blocks;

   /** Free chunks ordered by (size, address) */
   struct rb_tree free_tree;

   /** Unused anv_bo_heap_chunk structs, for reuse */
   struct list_head spare_chunks;
   uint32_t n_spare_chunks;
};

struct anv_bo_heaps {
   struct anv_bo_heap_pool pools[ANV_BO_HEAP_NOT_SUPPORTED];
};

enum pool_alloc_result {
   POOL_ALLOC_OK,
   POOL_ALLOC_NO_SPACE,
   POOL_ALLOC_OOM,
};

static inline uint64_t
chunk_address(const struct anv_bo_heap_chunk *chunk)
{
   return chunk->block->addr + chunk->offset;
}

/* Get a chunk struct, the caller initializes all the fields it uses. */
static struct anv_bo_heap_chunk *
pool_get_chunk(struct anv_bo_heap_pool *pool)
{
   if (!list_is_empty(&pool->spare_chunks)) {
      struct anv_bo_heap_chunk *chunk =
         list_first_entry(&pool->spare_chunks, struct anv_bo_heap_chunk, link);
      list_del(&chunk->link);
      pool->n_spare_chunks--;
      return chunk;
   }

   return vk_alloc(pool->alloc, sizeof(struct anv_bo_heap_chunk), 8,
                   VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
}

static void
pool_put_chunk(struct anv_bo_heap_pool *pool, struct anv_bo_heap_chunk *chunk)
{
   if (pool->n_spare_chunks >= ANV_BO_HEAP_MAX_SPARE_CHUNKS) {
      vk_free(pool->alloc, chunk);
      return;
   }

   list_add(&chunk->link, &pool->spare_chunks);
   pool->n_spare_chunks++;
}

static int
chunk_key_cmp(const struct anv_bo_heap_chunk *a,
              const struct anv_bo_heap_chunk *b)
{
   if (a->size != b->size)
      return a->size < b->size ? -1 : 1;

   const uint64_t a_addr = chunk_address(a), b_addr = chunk_address(b);
   if (a_addr != b_addr)
      return a_addr < b_addr ? -1 : 1;

   return 0;
}

/* rb_tree_insert() places the new node on the left of x when cmp(x, node) is
 * negative, so this gives us a tree sorted by increasing (size, address).
 */
static int
chunk_insert_cmp(const struct rb_node *x, const struct rb_node *node)
{
   return chunk_key_cmp(rb_node_data(struct anv_bo_heap_chunk, node, node),
                        rb_node_data(struct anv_bo_heap_chunk, x, node));
}

static void
pool_add_free_chunk(struct anv_bo_heap_pool *pool,
                    struct anv_bo_heap_chunk *chunk)
{
   assert(chunk->free);
   rb_tree_insert(&pool->free_tree, &chunk->node, chunk_insert_cmp);
}

static void
pool_remove_free_chunk(struct anv_bo_heap_pool *pool,
                       struct anv_bo_heap_chunk *chunk)
{
   assert(chunk->free);
   rb_tree_remove(&pool->free_tree, &chunk->node);
}

static bool
chunk_fits(const struct anv_bo_heap_chunk *chunk,
           uint64_t size, uint64_t alignment)
{
   const uint64_t start = chunk_address(chunk);
   const uint64_t aligned = align64(start, alignment);

   return aligned + size <= start + chunk->size;
}

/* First free chunk with chunk->size >= size */
static struct rb_node *
pool_lower_bound(struct anv_bo_heap_pool *pool, uint64_t size)
{
   struct rb_node *best = NULL;
   struct rb_node *x = pool->free_tree.root;
   while (x != NULL) {
      struct anv_bo_heap_chunk *chunk =
         rb_node_data(struct anv_bo_heap_chunk, x, node);
      if (chunk->size >= size) {
         best = x;
         x = x->left;
      } else {
         x = x->right;
      }
   }
   return best;
}

/* Find the smallest free chunk that can hold size bytes at the requested
 * alignment.
 *
 * Free chunks are sorted by size, not by how well they're aligned, so the
 * smallest chunks large enough may all fail the alignment. Rather than
 * walking the whole tree, look at a few candidates and then pick the
 * smallest chunk that fits regardless of its alignment (all chunks start at
 * a multiple of ANV_BO_HEAP_MIN_ALIGNMENT so the padding is at most
 * alignment - ANV_BO_HEAP_MIN_ALIGNMENT).
 */
static struct anv_bo_heap_chunk *
pool_find_best_fit(struct anv_bo_heap_pool *pool,
                   uint64_t size, uint64_t alignment)
{
   struct rb_node *n = pool_lower_bound(pool, size);
   for (unsigned i = 0; n != NULL && i < ANV_BO_HEAP_MAX_FIT_WALK;
        n = rb_node_next(n), i++) {
      struct anv_bo_heap_chunk *chunk =
         rb_node_data(struct anv_bo_heap_chunk, n, node);
      if (chunk_fits(chunk, size, alignment))
         return chunk;
   }

   if (n == NULL || alignment <= ANV_BO_HEAP_MIN_ALIGNMENT)
      return NULL;

   n = pool_lower_bound(pool, size + alignment - ANV_BO_HEAP_MIN_ALIGNMENT);
   if (n == NULL)
      return NULL;

   struct anv_bo_heap_chunk *chunk =
      rb_node_data(struct anv_bo_heap_chunk, n, node);
   assert(chunk_fits(chunk, size, alignment));
   return chunk;
}

/* Allocate a block and its parent BO. Called without the pool lock held
 * since this goes to the KMD.
 */
static struct anv_bo_heap_block *
block_create(struct anv_device *device, struct anv_bo_heap_pool *pool)
{
   struct anv_bo_heap_block *block =
      vk_zalloc(&device->vk.alloc, sizeof(*block), 8,
                VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
   if (!block)
      return NULL;

   const enum anv_bo_alloc_flags alloc_flags =
      anv_bo_heap_to_alloc_flags(pool->heap) | ANV_BO_ALLOC_HEAP;

   VkResult result = anv_device_alloc_bo(device, "bo_heap_block",
                                         ANV_BO_HEAP_BLOCK_SIZE, alloc_flags,
                                         0 /* explicit_address */,
                                         &block->bo);
   if (result != VK_SUCCESS) {
      vk_free(&device->vk.alloc, block);
      return NULL;
   }

   block->bo->size = block->bo->actual_size;
   block->addr = intel_uncanonical_address(device->info, block->bo->offset);
   block->pool = pool;
   list_inithead(&block->chunks);

   return block;
}

/* Free a block not (or no longer) part of the pool. Called without the pool
 * lock held since this goes to the KMD.
 */
static void
block_destroy(struct anv_device *device, struct anv_bo_heap_block *block)
{
   anv_device_release_bo(device, block->bo);
   vk_free(&device->vk.alloc, block);
}

/* Make a new block available for allocations, pool lock held. */
static bool
pool_insert_block(struct anv_bo_heap_pool *pool,
                  struct anv_bo_heap_block *block)
{
   struct anv_bo_heap_chunk *chunk = pool_get_chunk(pool);
   if (!chunk)
      return false;

   chunk->block = block;
   chunk->offset = 0;
   chunk->size = block->bo->size;
   chunk->free = true;
   list_addtail(&chunk->link, &block->chunks);
   pool_add_free_chunk(pool, chunk);

   list_addtail(&block->link, &pool->blocks);
   pool->n_empty_blocks++;

   return true;
}

/* Remove an empty block from the pool, pool lock held. The caller then
 * destroys it with block_destroy() after dropping the lock.
 */
static void
pool_detach_block(struct anv_bo_heap_pool *pool,
                  struct anv_bo_heap_block *block)
{
   assert(block->used == 0);
   assert(list_is_singular(&block->chunks));

   struct anv_bo_heap_chunk *chunk =
      list_first_entry(&block->chunks, struct anv_bo_heap_chunk, link);
   pool_remove_free_chunk(pool, chunk);
   pool_put_chunk(pool, chunk);

   list_del(&block->link);
}

/* Carve an allocation of size bytes at the given alignment out of the best
 * fitting free chunk. Any leading padding or trailing remainder is returned
 * to the free tree as new free chunks.
 */
static enum pool_alloc_result
pool_alloc(struct anv_bo_heap_pool *pool, uint64_t size, uint64_t alignment,
           struct anv_bo_heap_chunk **chunk_out)
{
   struct anv_bo_heap_chunk *chunk = pool_find_best_fit(pool, size, alignment);
   if (!chunk)
      return POOL_ALLOC_NO_SPACE;

   struct anv_bo_heap_block *block = chunk->block;

   const uint64_t start = chunk_address(chunk);
   const uint64_t pad = align64(start, alignment) - start;
   const uint64_t tail = chunk->size - pad - size;

   /* Get the bookkeeping first so we don't have to roll back the tree
    * changes on failure.
    */
   struct anv_bo_heap_chunk *pad_chunk = NULL, *tail_chunk = NULL;
   if (pad > 0) {
      pad_chunk = pool_get_chunk(pool);
      if (!pad_chunk)
         return POOL_ALLOC_OOM;
   }
   if (tail > 0) {
      tail_chunk = pool_get_chunk(pool);
      if (!tail_chunk) {
         if (pad_chunk)
            pool_put_chunk(pool, pad_chunk);
         return POOL_ALLOC_OOM;
      }
   }

   pool_remove_free_chunk(pool, chunk);

   if (pad_chunk) {
      pad_chunk->block = block;
      pad_chunk->offset = chunk->offset;
      pad_chunk->size = pad;
      pad_chunk->free = true;
      list_addtail(&pad_chunk->link, &chunk->link);
      pool_add_free_chunk(pool, pad_chunk);

      chunk->offset += pad;
      chunk->size -= pad;
   }

   if (tail_chunk) {
      tail_chunk->block = block;
      tail_chunk->offset = chunk->offset + size;
      tail_chunk->size = tail;
      tail_chunk->free = true;
      list_add(&tail_chunk->link, &chunk->link);
      pool_add_free_chunk(pool, tail_chunk);

      chunk->size = size;
   }

   assert(chunk->size == size);
   chunk->free = false;

   *chunk_out = chunk;
   return POOL_ALLOC_OK;
}

/* Return a chunk to the free tree, merging it with its free neighbours. */
static void
pool_free(struct anv_bo_heap_pool *pool, struct anv_bo_heap_chunk *chunk)
{
   struct anv_bo_heap_block *block = chunk->block;

   assert(!chunk->free);
   chunk->free = true;

   /* Coalesce with the previous chunk */
   if (chunk->link.prev != &block->chunks) {
      struct anv_bo_heap_chunk *prev =
         list_entry(chunk->link.prev, struct anv_bo_heap_chunk, link);
      if (prev->free) {
         assert(prev->offset + prev->size == chunk->offset);
         pool_remove_free_chunk(pool, prev);
         prev->size += chunk->size;
         list_del(&chunk->link);
         pool_put_chunk(pool, chunk);
         chunk = prev;
      }
   }

   /* Coalesce with the next chunk */
   if (chunk->link.next != &block->chunks) {
      struct anv_bo_heap_chunk *next =
         list_entry(chunk->link.next, struct anv_bo_heap_chunk, link);
      if (next->free) {
         assert(chunk->offset + chunk->size == next->offset);
         pool_remove_free_chunk(pool, next);
         chunk->size += next->size;
         list_del(&next->link);
         pool_put_chunk(pool, next);
      }
   }

   pool_add_free_chunk(pool, chunk);
}

static inline bool
anv_bo_heap_is_disabled(struct anv_device *device)
{
   return device->bo_heaps == NULL;
}

struct anv_bo *
anv_bo_heap_alloc(struct anv_device *device, const char *name,
                  uint64_t requested_size, uint32_t alignment,
                  enum anv_bo_alloc_flags alloc_flags)
{
   MESA_TRACE_FUNC();
   if (anv_bo_heap_is_disabled(device))
      return NULL;

   const enum anv_bo_heap heap = anv_bo_alloc_flags_to_bo_heap(device, alloc_flags);
   if (heap == ANV_BO_HEAP_NOT_SUPPORTED)
      return NULL;

   /* Same as slabs, don't suballocate small AUX_TT_ALIGNED buffers when the
    * AUX alignment is large, the padding would waste too much memory.
    */
   if ((alloc_flags & ANV_BO_ALLOC_AUX_TT_ALIGNED) &&
       (intel_aux_map_get_alignment(device->aux_map_ctx) >= 1024 * 1024) &&
       (requested_size < (1024 * 1024 / 2)))
      return NULL;

   if (requested_size > ANV_BO_HEAP_MAX_ALLOC_SIZE ||
       alignment > ANV_BO_HEAP_MAX_ALLOC_SIZE)
      return NULL;

   const uint64_t size = align64(MAX2(requested_size, 1),
                                 ANV_BO_HEAP_MIN_ALIGNMENT);
   const uint64_t align = MAX2(alignment, ANV_BO_HEAP_MIN_ALIGNMENT);
   assert(util_is_power_of_two_nonzero64(align));

   struct anv_bo_heap_pool *pool = &device->bo_heaps->pools[heap];

   simple_mtx_lock(&pool->mutex);

   struct anv_bo_heap_chunk *chunk = NULL;
   enum pool_alloc_result res = pool_alloc(pool, size, align, &chunk);
   if (res == POOL_ALLOC_NO_SPACE) {
      /* Like pb_slabs, drop the lock while we get a new parent BO from the
       * KMD. Racing threads may end up adding more than one block, the
       * extra ones get released once empty.
       */
      simple_mtx_unlock(&pool->mutex);
      struct anv_bo_heap_block *new_block = block_create(device, pool);
      if (!new_block)
         return NULL;
      simple_mtx_lock(&pool->mutex);

      if (pool_insert_block(pool, new_block)) {
         anv_bo_stats_heap_parent_alloc(device, heap, new_block->bo->size);
         res = pool_alloc(pool, size, align, &chunk);
      } else {
         simple_mtx_unlock(&pool->mutex);
         block_destroy(device, new_block);
         return NULL;
      }
   }

   if (res != POOL_ALLOC_OK) {
      simple_mtx_unlock(&pool->mutex);
      return NULL;
   }

   struct anv_bo_heap_block *block = chunk->block;
   if (block->used == 0) {
      assert(pool->n_empty_blocks > 0);
      pool->n_empty_blocks--;
   }
   block->used += size;

   simple_mtx_unlock(&pool->mutex);

   anv_bo_stats_heap_alloc(device, heap, size);

   struct anv_bo *parent = block->bo;
   struct anv_bo *bo = &chunk->bo;
   *bo = (struct anv_bo) {
      .name = name,
      .vma_heap = parent->vma_heap,
      .gem_handle = parent->gem_handle,
      .refcount = 1,
      .offset = intel_canonical_address(device->info, chunk_address(chunk)),
      .size = requested_size,
      .actual_size = chunk->size,
      .flags = device->kmd_backend->bo_alloc_flags_to_bo_flags(device, alloc_flags),
      .alloc_flags = alloc_flags,
      .parent = parent,
      .from_bo_heap = true,
   };

   assert(bo->flags == parent->flags);
   assert((intel_uncanonical_address(device->info, bo->offset) & (align - 1)) == 0);

   if (alloc_flags & ANV_BO_ALLOC_MAPPED) {
      if (anv_device_map_bo(device, bo, 0, bo->size, NULL, &bo->map) != VK_SUCCESS) {
         anv_bo_heap_free(device, bo);
         return NULL;
      }
   }

   return bo;
}

void
anv_bo_heap_free(struct anv_device *device, struct anv_bo *bo)
{
   MESA_TRACE_FUNC();
   assert(bo->parent && bo->from_bo_heap);

   if (bo->map) {
      anv_device_unmap_bo(device, bo, bo->map, bo->size, false /* replace */);
      bo->map = NULL;
   }

   bo->refcount = 0;

   struct anv_bo_heap_chunk *chunk =
      container_of(bo, struct anv_bo_heap_chunk, bo);
   struct anv_bo_heap_block *block = chunk->block;
   struct anv_bo_heap_pool *pool = block->pool;
   const uint64_t size = chunk->size;

   simple_mtx_lock(&pool->mutex);

   assert(block->used >= size);
   block->used -= size;

   /* chunk may be recycled past this point */
   pool_free(pool, chunk);

   struct anv_bo_heap_block *destroy_block = NULL;
   if (block->used == 0) {
      if (pool->n_empty_blocks >= ANV_BO_HEAP_MAX_EMPTY_BLOCKS) {
         pool_detach_block(pool, block);
         destroy_block = block;
      } else {
         pool->n_empty_blocks++;
      }
   }

   simple_mtx_unlock(&pool->mutex);

   anv_bo_stats_heap_free(device, pool->heap, size);

   if (destroy_block) {
      anv_bo_stats_heap_parent_free(device, pool->heap, destroy_block->bo->size);
      block_destroy(device, destroy_block);
   }
}

bool
anv_bo_heap_init(struct anv_device *device)
{
   device->bo_heaps = NULL;

   if (ANV_DEBUG(NO_HEAP))
      return true;

   /* feature requirement */
   if (!device->info->has_mmap_offset || !device->info->has_partial_mmap_offset)
      return true;

   struct anv_bo_heaps *heaps =
      vk_zalloc(&device->vk.alloc, sizeof(*heaps), 8,
                VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
   if (!heaps)
      return false;

   for (unsigned i = 0; i < ARRAY_SIZE(heaps->pools); i++) {
      struct anv_bo_heap_pool *pool = &heaps->pools[i];

      simple_mtx_init(&pool->mutex, mtx_plain);
      pool->alloc = &device->vk.alloc;
      pool->heap = i;
      list_inithead(&pool->blocks);
      rb_tree_init(&pool->free_tree);
      list_inithead(&pool->spare_chunks);
   }

   device->bo_heaps = heaps;

   return true;
}

void
anv_bo_heap_deinit(struct anv_device *device)
{
   if (anv_bo_heap_is_disabled(device))
      return;

   struct anv_bo_heaps *heaps = device->bo_heaps;

   for (unsigned i = 0; i < ARRAY_SIZE(heaps->pools); i++) {
      struct anv_bo_heap_pool *pool = &heaps->pools[i];

      list_for_each_entry_safe(struct anv_bo_heap_block, block,
                               &pool->blocks, link) {
         list_for_each_entry_safe(struct anv_bo_heap_chunk, chunk,
                                  &block->chunks, link)
            vk_free(&device->vk.alloc, chunk);
         anv_bo_stats_heap_parent_free(device, pool->heap, block->bo->size);
         anv_device_release_bo(device, block->bo);
         vk_free(&device->vk.alloc, block);
      }

      list_for_each_entry_safe(struct anv_bo_heap_chunk, chunk,
                               &pool->spare_chunks, link)
         vk_free(&device->vk.alloc, chunk);

      simple_mtx_destroy(&pool->mutex);
   }

   vk_free(&device->vk.alloc, heaps);
   device->bo_heaps = NULL;
}
