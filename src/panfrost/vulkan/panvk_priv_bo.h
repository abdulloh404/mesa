/*
 * Copyright © 2021 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#ifndef PANVK_PRIV_BO_H
#define PANVK_PRIV_BO_H

#include <vulkan/vulkan_core.h>

#include "util/list.h"
#include "util/u_atomic.h"

struct panvk_kmod_bo;

enum panvk_priv_bo_type {
   /* Normal BO is mapped in GPU space only. */
   PANVK_PRIV_BO_TYPE_NORMAL,

   /* Sync BO is mapped in FW's syncobj VA space only. */
   PANVK_PRIV_BO_TYPE_SYNC,

   /* BO is mapped on the GPU side and FW VM. This
    * lets the GPU access the seqno/error fields which needed for
    * events and queries. */
   PANVK_PRIV_BO_TYPE_SYNC_AND_GPU,
};

/* Used for internal object allocation. */
struct panvk_priv_bo {
   enum panvk_priv_bo_type type;
   struct list_head node;
   uint64_t refcnt;
   uint32_t flags;
   struct panvk_device *dev;
   struct pan_kmod_bo *bo;
   struct {
      uint64_t sync;
      uint64_t dev;
      void *host;
   } addr;
};

VkResult panvk_priv_bo_create(struct panvk_device *dev,
                              enum panvk_priv_bo_type type, uint64_t size,
                              uint32_t flags, VkSystemAllocationScope scope,
                              const char *label, struct panvk_priv_bo **out);

static inline struct panvk_priv_bo *
panvk_priv_bo_ref(struct panvk_priv_bo *bo)
{
   assert(p_atomic_read(&bo->refcnt) > 0);
   p_atomic_inc(&bo->refcnt);
   return bo;
}

void panvk_priv_bo_flush(struct panvk_priv_bo *bo, size_t offset, size_t size);
void panvk_priv_bo_invalidate(struct panvk_priv_bo *bo, size_t offset, size_t size);

void panvk_priv_bo_unref(struct panvk_priv_bo *bo);

#endif
