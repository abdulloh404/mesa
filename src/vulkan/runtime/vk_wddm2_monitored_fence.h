/*
 * Copyright © 2021 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */
#ifndef VK_DXGI_FENCE_H
#define VK_DXGI_FENCE_H

#include "vk_sync.h"

#include "util/macros.h"

#ifdef __cplusplus
extern "C" {
#endif

struct vk_queue;

extern const struct vk_sync_type vk_wddm2_monitored_fence_type;

struct vk_wddm2_monitored_fence {
   struct vk_sync base;

   uint32_t handle;
   uint64_t *value_map;
};

void vk_wddm2_monitored_fence_finish(struct vk_device *device,
                                     struct vk_sync *sync);

static inline bool
vk_sync_type_is_wddm2_monitored_fence(const struct vk_sync_type *type)
{
   return type->finish == vk_wddm2_monitored_fence_finish;
}

static inline struct vk_wddm2_monitored_fence *
vk_sync_as_wddm2_monitored_fence(struct vk_sync *sync)
{
   if (!vk_sync_type_is_wddm2_monitored_fence(sync->type))
      return NULL;

   return container_of(sync, struct vk_wddm2_monitored_fence, base);
}

static inline uint64_t
vk_wddm2_monitored_fence_wait_value(const struct vk_sync_wait *wait)
{
   bool is_timeline = !!(wait->sync->flags & VK_SYNC_IS_TIMELINE);
   return is_timeline ? wait->wait_value : 1;
}

static inline uint64_t
vk_wddm2_monitored_fence_signal_value(const struct vk_sync_signal *signal)
{
   bool is_timeline = !!(signal->sync->flags & VK_SYNC_IS_TIMELINE);
   return is_timeline ? signal->signal_value : 1;
}

/** Signal the signal syncobjs with the union/merge of the wait syncobjs
 *
 * This is an implementation of vk_device::copy_sync_payloads for drivers
 * which use WDDM2 monitored fences as their only core synchronization primitive.
 * Internally, it uses temporary synchronization-only WDDM2 context to submit
 * waits and signals to
 */
VkResult vk_wddm2_monitored_fence_copy_payloads(struct vk_device *device,
                                                uint32_t wait_count,
                                                const struct vk_sync_wait *waits,
                                                uint32_t signal_count,
                                                const struct vk_sync_signal *signals);

#ifdef __cplusplus
}
#endif

#endif /* VK_DXGI_FENCE_H */
