/*
 * Copyright © 2025 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */
#ifndef NVK_EMBEDDED_SAMPLER_HEAP_H
#define NVK_EMBEDDED_SAMPLER_HEAP_H 1

#include "nvk_descriptor_types.h"

#include "nvkmd/nvkmd.h"

#include "util/list.h"
#include "util/u_atomic.h"

struct nvk_device;
struct set;

struct nvk_embedded_sampler {
   /** Reference count */
   uint32_t refcnt;

   /** Index in the embedded sampler heap */
   uint32_t index;

   union {
      /** Sampler data */
      struct nvk_sampler_descriptor desc;

      /* Link in nvk_embedded_sampler_heap::free_samplers */
      struct list_head free_link;
   };
};

static inline struct nvk_embedded_sampler *
nvk_embedded_sampler_ref(struct nvk_embedded_sampler *samp)
{
   p_atomic_inc(&samp->refcnt);
   return samp;
}

struct nvk_embedded_sampler_heap {
   simple_mtx_t mutex;

   struct nvkmd_mem *mem;
   uint32_t next_index;

   struct nvk_embedded_sampler internal_samplers[NVK_MAX_INTERNAL_SAMPLERS];
   struct set *samplers;

   struct list_head free_samplers;
};

VkResult nvk_embedded_sampler_heap_init(struct nvk_device *dev,
                                        struct nvk_embedded_sampler_heap *heap);

void nvk_embedded_sampler_heap_finish(struct nvk_device *dev,
                                      struct nvk_embedded_sampler_heap *heap);

VkResult nvk_embedded_sampler_heap_get(struct nvk_device *dev,
                                       struct nvk_embedded_sampler_heap *heap,
                                       struct nvk_sampler_descriptor desc,
                                       bool internal,
                                       struct nvk_embedded_sampler **samp_out);

void nvk_embedded_sampler_heap_put(struct nvk_device *dev,
                                   struct nvk_embedded_sampler_heap *heap,
                                   struct nvk_embedded_sampler *samp);

static inline uint64_t
nvk_embedded_sampler_heap_base_address(struct nvk_embedded_sampler_heap *heap)
{
   return heap->mem->va->addr;
}

#endif /* define NVK_EMBEDDED_SAMPLER_HEAP_H */
