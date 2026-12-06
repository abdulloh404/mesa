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
#ifndef VK_WDDM2_MONITORED_FENCE_H
#define VK_WDDM2_MONITORED_FENCE_H

#include "vk_sync.h"

#include "util/macros.h"

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && !defined(_WINDEF_)
typedef void *HANDLE;
#endif


extern const struct vk_sync_type vk_wddm2_monitored_fence_type;

/* Binary payloads on a monitored fence: 0 is unsignaled and 1 is signaled,
 * and resets rewind the fence to 0.  Unlike vk_sync_binary on top of the
 * timeline type, the whole payload is the kernel object, so it can be shared.
 * It doesn't support GPU waits, which can't unsignal it, so the runtime only
 * picks it for fences.
 */
extern const struct vk_sync_type vk_wddm2_monitored_fence_binary_type;

/* A vk_sync backed by a WDDM2 monitored fence (D3DDDI_MONITORED_FENCE) */
struct vk_wddm2_monitored_fence {
   struct vk_sync base;

   /* D3DKMT_HANDLE of the synchronization object */
   uint32_t handle;
#ifdef _WIN32
   /* NT handle used to share the fence, or NULL if it is not shareable */
   HANDLE shared_handle;
#endif
   /* Read-only CPU mapping of the current fence value */
   uint64_t *value_map;
};

static inline bool
vk_sync_type_is_wddm2_monitored_fence(const struct vk_sync_type *type)
{
   return type == &vk_wddm2_monitored_fence_type ||
          type == &vk_wddm2_monitored_fence_binary_type;
}

/* Converts the value of a wait or signal on sync to a monitored fence value:
 * value itself for timelines, 1 for binary payloads.
 */
static inline uint64_t
vk_wddm2_monitored_fence_value(const struct vk_sync *sync, uint64_t value)
{
   return (sync->flags & VK_SYNC_IS_TIMELINE) ? value : 1;
}

static inline struct vk_wddm2_monitored_fence *
vk_sync_as_wddm2_monitored_fence(struct vk_sync *sync)
{
   if (!vk_sync_type_is_wddm2_monitored_fence(sync->type))
      return NULL;

   return container_of(sync, struct vk_wddm2_monitored_fence, base);
}

/* Queries the device execution state and marks the device lost if it is not
 * active.
 */
VkResult vk_wddm2_check_device_status(struct vk_device *device);

#ifdef __cplusplus
}
#endif

#endif /* VK_WDDM2_MONITORED_FENCE_H */
