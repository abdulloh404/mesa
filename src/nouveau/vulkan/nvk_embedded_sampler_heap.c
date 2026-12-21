/*
 * Copyright © 2025 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */

#include "nvk_embedded_sampler_heap.h"

#include "nvk_device.h"

#include "util/hash_table.h"
#include "util/set.h"

#include <string.h>

static uint32_t
vk_embedded_sampler_hash(const void *_s)
{
   const struct nvk_embedded_sampler *s = _s;
   return _mesa_hash_data(&s->desc, sizeof(s->desc));
}

static bool
vk_embedded_sampler_equals(const void *_a, const void *_b)
{
   const struct nvk_embedded_sampler *a = _a, *b = _b;
   return !memcmp(&a->desc, &b->desc, sizeof(a->desc));
}

VkResult
nvk_embedded_sampler_heap_init(struct nvk_device *dev,
                               struct nvk_embedded_sampler_heap *heap)
{
   VkResult result;

   memset(heap, 0, sizeof(*heap));

   if (dev->nvkmd) {
      result = nvkmd_dev_alloc_mapped_mem(dev->nvkmd, &dev->vk.base,
                                          NVK_EMBEDDED_SAMPLER_HEAP_SIZE, 0,
                                          NVKMD_MEM_LOCAL, NVKMD_MEM_MAP_WR,
                                          &heap->mem);
      if (result != VK_SUCCESS)
         return result;
   }

   for (uint32_t i = 0; i < NVK_MAX_INTERNAL_SAMPLERS; i++)
      heap->internal_samplers[i].index = i;

   heap->next_index = NVK_MAX_INTERNAL_SAMPLERS;
   heap->samplers = _mesa_set_create(NULL, vk_embedded_sampler_hash,
                                     vk_embedded_sampler_equals);
   list_inithead(&heap->free_samplers);

   simple_mtx_init(&heap->mutex, mtx_plain);

   return VK_SUCCESS;
}

static void
free_sampler_entry(struct set_entry *entry)
{
   free((void *)entry->key);
}

void
nvk_embedded_sampler_heap_finish(struct nvk_device *dev,
                                 struct nvk_embedded_sampler_heap *heap)
{
   simple_mtx_destroy(&heap->mutex);

   assert(heap->samplers->entries == 0);
   _mesa_set_destroy(heap->samplers, free_sampler_entry);

   list_for_each_entry_safe(struct nvk_embedded_sampler, samp,
                            &heap->free_samplers, free_link)
      free(samp);

   if (heap->mem != NULL)
      nvkmd_mem_unref(heap->mem);
}

static VkResult
nvk_embedded_sampler_heap_get_internal_locked(struct nvk_device *dev,
                                              struct nvk_embedded_sampler_heap *heap,
                                              struct nvk_sampler_descriptor desc,
                                              struct nvk_embedded_sampler **samp_out)
{
   for (uint32_t i = 0; i < NVK_MAX_INTERNAL_SAMPLERS; i++) {
      struct nvk_embedded_sampler *samp = &heap->internal_samplers[i];
      if (p_atomic_read(&samp->refcnt) == 0 ||
          memcmp(&desc, &samp->desc, sizeof(desc)))
         continue;

      *samp_out = nvk_embedded_sampler_ref(&heap->internal_samplers[i]);
      return VK_SUCCESS;
   }

   for (uint32_t i = 0; i < NVK_MAX_INTERNAL_SAMPLERS; i++) {
      struct nvk_embedded_sampler *samp = &heap->internal_samplers[i];
      if (p_atomic_read(&samp->refcnt) > 0)
         continue;

      assert(samp->index == i);

      samp->desc = desc;

      if (heap->mem != NULL) {
         void *map = heap->mem->map + samp->index * sizeof(desc);
         memcpy(map, &desc, sizeof(desc));
      }

      *samp_out = nvk_embedded_sampler_ref(samp);
      return VK_SUCCESS;
   }

   return vk_errorf(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY,
                    "Failed to allocate internal sampler");
}

static VkResult
nvk_embedded_sampler_heap_get_locked(struct nvk_device *dev,
                                     struct nvk_embedded_sampler_heap *heap,
                                     struct nvk_sampler_descriptor desc,
                                     struct nvk_embedded_sampler **samp_out)
{
   const struct nvk_embedded_sampler key = {
      .desc = desc,
   };

   struct set_entry *entry = _mesa_set_search(heap->samplers, &key);
   if (entry != NULL) {
      *samp_out = nvk_embedded_sampler_ref((void *)entry->key);
      return VK_SUCCESS;
   }

   struct nvk_embedded_sampler *samp;
   if (!list_is_empty(&heap->free_samplers)) {
      samp = list_first_entry(&heap->free_samplers,
                              struct nvk_embedded_sampler, free_link);
      assert(samp->refcnt == 0);
      list_del(&samp->free_link);
   } else {
      samp = calloc(1, sizeof(*samp));
      if (samp == NULL)
         return vk_error(dev, VK_ERROR_OUT_OF_HOST_MEMORY);
      samp->index = heap->next_index++;
   }

   assert(samp->index >= NVK_MAX_INTERNAL_SAMPLERS);

   samp->desc = desc;

   if (heap->mem != NULL) {
      void *map = heap->mem->map + samp->index * sizeof(desc);
      memcpy(map, &desc, sizeof(desc));
   }

   _mesa_set_add(heap->samplers, samp);

   *samp_out = nvk_embedded_sampler_ref(samp);

   return VK_SUCCESS;
}

VkResult
nvk_embedded_sampler_heap_get(struct nvk_device *dev,
                              struct nvk_embedded_sampler_heap *heap,
                              struct nvk_sampler_descriptor desc,
                              bool internal,
                              struct nvk_embedded_sampler **samp_out)
{
   VkResult result;

   simple_mtx_lock(&heap->mutex);
   if (internal) {
      result = nvk_embedded_sampler_heap_get_internal_locked(dev, heap, desc,
                                                             samp_out);
   } else {
      result = nvk_embedded_sampler_heap_get_locked(dev, heap, desc,
                                                    samp_out);
   }
   simple_mtx_unlock(&heap->mutex);

   return result;
}

static void
nvk_embedded_sampler_heap_put_locked(struct nvk_device *dev,
                                     struct nvk_embedded_sampler_heap *heap,
                                     struct nvk_embedded_sampler *samp)
{
   if (!p_atomic_dec_zero(&samp->refcnt))
      return;

   if (samp->index < NVK_MAX_INTERNAL_SAMPLERS) {
      /* Nothing to do.  Once we've decremented the refcnt to zero under
       * the lock, the sampler is freed.
       */
   } else {
      _mesa_set_remove_key(heap->samplers, samp);

      samp->desc = (struct nvk_sampler_descriptor) { };

      if (heap->mem != NULL) {
         STATIC_ASSERT(sizeof(samp->desc) == NVK_SAMPLER_HEADER_SIZE);
         void *map = heap->mem->map + samp->index * NVK_SAMPLER_HEADER_SIZE;
         memset(map, 0, NVK_SAMPLER_HEADER_SIZE);
      }

      list_addtail(&samp->free_link, &heap->free_samplers);
   }
}

void
nvk_embedded_sampler_heap_put(struct nvk_device *dev,
                              struct nvk_embedded_sampler_heap *heap,
                              struct nvk_embedded_sampler *samp)
{
   if (p_atomic_dec_not_one(&samp->refcnt))
      return;

   simple_mtx_lock(&heap->mutex);
   nvk_embedded_sampler_heap_put_locked(dev, heap, samp);
   simple_mtx_unlock(&heap->mutex);
}
