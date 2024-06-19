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

#include "vk_wddm2_monitored_fence.h"

#include <inttypes.h>

#include "util/os_time.h"
#include "util/u_atomic.h"

/* Windows headers conflict with Wayland and XLib headers */
#undef VK_USE_PLATFORM_WAYLAND_KHR
#undef VK_USE_PLATFORM_XLIB_KHR
#undef VK_USE_PLATFORM_XLIB_XRANDR_EXT

#include "vk_device.h"
#include "vk_log.h"
#include "vk_queue.h"
#include "vk_util.h"

/* Windows headers need to be included dead last because they have lots of
 * #defines which may mess with other included headers.
 */
#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <winddk_compat.h>
#include <d3dkmthk.h>
#include <d3dukmdt.h>

#include "wddm.h"
#include "wddm_sync_provider.h"

static struct vk_wddm2_monitored_fence *
to_wddm2_monitored_fence(struct vk_sync *sync)
{
   assert(vk_sync_type_is_wddm2_monitored_fence(sync->type));
   return container_of(sync, struct vk_wddm2_monitored_fence, base);
}

static struct wddm_sync
to_wddm_sync(struct vk_sync *sync)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);

   return (struct wddm_sync) {
      .handle = fence->handle,
      .value_map = fence->value_map,
   };
}

static VkResult
vk_wddm2_monitored_fence_init(struct vk_device *device,
                              struct vk_sync *sync,
                              uint64_t initial_value)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);

   struct wddm_sync_provider *sp = to_wddm_sync_provider(device->sync);
   const bool shared = !!(sync->flags & VK_SYNC_IS_SHAREABLE);

   struct wddm_sync wsync = {};

   struct wddm_sync_create_info create_info = {
      .initial_value = initial_value,
      .shared = shared,
      .gpu_access = false,
   };
   NTSTATUS status = wddm_create_sync(sp->device, &create_info, &wsync);
   if (!NT_SUCCESS(status))
      return VK_ERROR_UNKNOWN;

   fence->handle = wsync.handle;
   fence->value_map = (void *) wsync.value_map;

   return VK_SUCCESS;
}

void
vk_wddm2_monitored_fence_finish(struct vk_device *device,
                                struct vk_sync *sync)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);

   assert(device->sync->destroy(device->sync, fence->handle) == 0);
}

static VkResult
vk_wddm2_monitored_fence_signal(struct vk_device *device,
                                struct vk_sync *sync,
                                uint64_t value)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);

   const bool binary = !(sync->flags & VK_SYNC_IS_TIMELINE);
   if (binary) {
      assert(value == 0);
      return device->sync->signal(device->sync, &fence->handle, 1) < 0 ?
         VK_ERROR_UNKNOWN : VK_SUCCESS;
   } else {
      assert(value > p_atomic_read(fence->value_map));
      return device->sync->timeline_signal(device->sync, &fence->handle, &value, 1) < 0 ?
         VK_ERROR_UNKNOWN : VK_SUCCESS;
   }
}


static VkResult
vk_wddm2_monitored_fence_reset(struct vk_device *device,
                               struct vk_sync *sync)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);
   assert(!(sync->flags & VK_SYNC_IS_TIMELINE));

   return device->sync->reset(device->sync, &fence->handle, 1) < 0 ?
      VK_ERROR_UNKNOWN : VK_SUCCESS;
}

static VkResult
vk_wddm2_monitored_fence_get_value(struct vk_device *device,
                                   struct vk_sync *sync,
                                   uint64_t *value)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);
   *value = p_atomic_read(fence->value_map);
   return VK_SUCCESS;
}

static VkResult
create_async_event(struct vk_device *device, HANDLE *event_out)
{
   HANDLE event = CreateEventA(NULL, true, false, NULL);
   if (event == NULL)
      return vk_errorf(device, VK_ERROR_UNKNOWN, "CreateEvent failed");

   *event_out = (void *)(intptr_t)event;

   return VK_SUCCESS;
}

static VkResult
wait_async_event(struct vk_device *device, HANDLE async_event,
                 uint64_t rel_timeout_ns)
{
   /* Both poll() and WaitForSingleObject() take a relative timeout in
    * milliseconds as a 32-bit number.  For poll(), it's signed.
    */
   uint64_t rel_timeout_ms = DIV_ROUND_UP(rel_timeout_ns, 1000 * 1000);
   if (rel_timeout_ms > INT32_MAX)
      rel_timeout_ms = INT32_MAX;

   DWORD ret = WaitForSingleObject(async_event, rel_timeout_ms);
   switch (ret) {
   case WAIT_TIMEOUT:
      return VK_TIMEOUT;
   case WAIT_OBJECT_0:
      return VK_SUCCESS;
   default:
      return vk_errorf(device, VK_ERROR_UNKNOWN,
                      "WaitForSingleObject failed with 0x%lx", ret);
   }
}

static VkResult
vk_wddm2_monitored_fence_wait_many(struct vk_device *device,
                                   uint32_t wait_count,
                                   const struct vk_sync_wait *waits,
                                   enum vk_sync_wait_flags wait_flags,
                                   uint64_t abs_timeout_ns)
{
   VkResult result;

   struct wddm_sync_provider *sp = to_wddm_sync_provider(device->sync);

   /* It seems that dxgkrnl actually properly supports wait-before-signal in
    * some situations (i.e. everywhere except on present where it blocks until
    * the signal is at least pending)
    */
   if (wait_flags & VK_SYNC_WAIT_PENDING)
      return VK_SUCCESS;

   /* Quick poll all the fences ourselves.  We may not have to call into the
    * kernel at all.
    */
   uint32_t ready = 0;
   for (uint32_t i = 0; i < wait_count; i++) {
      struct vk_wddm2_monitored_fence *fence =
         to_wddm2_monitored_fence(waits[i].sync);
      uint64_t wait_value = vk_wddm2_monitored_fence_wait_value(&waits[i]);

      if (p_atomic_read(fence->value_map) >= wait_value)
         ready++;
   }
   if (ready == wait_count || ((wait_flags & VK_SYNC_WAIT_ANY) && ready > 0))
      return VK_SUCCESS;

   if (abs_timeout_ns == 0)
      return VK_TIMEOUT;

   uint64_t now_ns = os_time_get_nano();
   if (abs_timeout_ns <= now_ns)
      return VK_TIMEOUT;

   HANDLE async_event = 0;
   result = create_async_event(device, &async_event);
   if (unlikely(result != VK_SUCCESS))
      return result;

   STACK_ARRAY(uint32_t, handles, wait_count);
   STACK_ARRAY(uint64_t, wait_values, wait_count);

   for (uint64_t i = 0; i < wait_count; i++) {
      handles[i] = to_wddm2_monitored_fence(waits[i].sync)->handle,
      wait_values[i] = vk_wddm2_monitored_fence_wait_value(&waits[i]);
   }

   bool wait_any = !!(wait_flags & VK_SYNC_WAIT_ANY);

   NTSTATUS status = wddm_wait_syncs_from_cpu(sp->device, wait_count, handles,
                                              wait_values, wait_any,
                                              (uintptr_t) async_event);
   STACK_ARRAY_FINISH(handles);
   STACK_ARRAY_FINISH(wait_values);

   if (unlikely(!NT_SUCCESS(status))) {
      result = VK_ERROR_UNKNOWN;
      goto fail_close_event;
   }

   /* We loop here for a couple reasons:
    *
    *  1. Windows WaitForSingleObject has a maximum timeout of 49.7 days
    *     and poll() has a maximum timeout of 24.8 days (UINT_MAX and
    *     INT_MAX in milliseconds, respectively).
    *
    *  2. At least poll() can return early due to an interrupt.
    *
    *  3. They're both in milliseconds and we're not 100% sure about OS
    *     rounding so it's safer to do our own check.
    */
   do {
      /* We already know this won't overflow because of the
       * `abs_timeout_ns <= now_ns` case above.
       */
      uint64_t rel_timeout_ns = abs_timeout_ns - now_ns;

      result = wait_async_event(device, async_event, rel_timeout_ns);
      if (unlikely(result != VK_SUCCESS))
         goto fail_close_event;

      now_ns = os_time_get_nano();
   } while (abs_timeout_ns <= now_ns);

fail_close_event:
   CloseHandle(async_event);

   return result;
}

static VkResult
vk_wddm2_monitored_fence_import_opaque_win32_handle(struct vk_device *device,
                                                    struct vk_sync *sync,
                                                    void *handle,
                                                    const wchar_t *name)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);
   struct wddm_sync_provider *sp = to_wddm_sync_provider(device->sync);

   uintptr_t nt_handle = (uintptr_t) handle;

   if (name != NULL) {
      assert(handle == NULL);
      NTSTATUS status = wddm_open_sync_nt_handle_from_name(sp->device, name,
         D3DDDI_SYNC_OBJECT_ALL_ACCESS, &nt_handle);
      if (!NT_SUCCESS(status))
         return vk_errorf(device, VK_ERROR_INVALID_EXTERNAL_HANDLE,
                          "WIN32 handle import failed");
   }

   const bool shared = !!(sync->flags & VK_SYNC_IS_SHAREABLE);
   struct wddm_sync wsync = {};
   NTSTATUS status = wddm_open_sync_from_nt_handle(sp->device, nt_handle,
                                                   shared, false, &wsync);
   if (!NT_SUCCESS(status))
      return vk_errorf(device, VK_ERROR_INVALID_EXTERNAL_HANDLE,
                       "WIN32 handle import failed");

   vk_wddm2_monitored_fence_finish(device, sync);

   fence->handle = wsync.handle;
   fence->value_map = (void *) wsync.value_map;

   return VK_SUCCESS;
}

static VkResult
vk_wddm2_monitored_fence_export_opaque_win32_handle(struct vk_device *device,
                                                    struct vk_sync *sync,
                                                    void **handle)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);
   struct wddm_sync_provider *sp = to_wddm_sync_provider(device->sync);

   struct wddm_share_info share_info = {
      .access = D3DDDI_SYNC_OBJECT_ALL_ACCESS,
   };

   uintptr_t nt_handle = 0;
   NTSTATUS status = wddm_share_objects(sp->device, &share_info, 1,
                                        &fence->handle, &nt_handle);
   if (!NT_SUCCESS(status))
      return vk_errorf(device, VK_ERROR_UNKNOWN, "WIN32 handle export failed");

   *handle = (HANDLE) nt_handle;

   return VK_SUCCESS;
}

static VkResult
vk_wddm2_monitored_fence_move(struct vk_device *device,
                              struct vk_sync *dst,
                              struct vk_sync *src)
{
   struct vk_wddm2_monitored_fence *dst_fence = to_wddm2_monitored_fence(dst);
   struct vk_wddm2_monitored_fence *src_fence = to_wddm2_monitored_fence(src);

   VkResult result = vk_wddm2_monitored_fence_reset(device, dst);
   if (unlikely(result != VK_SUCCESS))
      return result;

   SWAP(dst_fence->handle,    src_fence->handle);
   SWAP(dst_fence->value_map, src_fence->value_map);

   return VK_SUCCESS;
}

VkResult
vk_wddm2_monitored_fence_copy_payloads(struct vk_device *device,
                                       uint32_t wait_count,
                                       const struct vk_sync_wait *waits,
                                       uint32_t signal_count,
                                       const struct vk_sync_signal *signals)
{
   STACK_ARRAY(uint32_t, wait_handles, wait_count);
   STACK_ARRAY(uint64_t, wait_values, wait_count);
   STACK_ARRAY(uint32_t, signal_handles, signal_count);
   STACK_ARRAY(uint64_t, signal_values, signal_count);

   for (uint64_t i = 0; i < wait_count; i++) {
      wait_handles[i] = to_wddm2_monitored_fence(waits[i].sync)->handle,
      wait_values[i] = vk_wddm2_monitored_fence_wait_value(&waits[i]);
   }

   for (uint64_t i = 0; i < signal_count; i++) {
      signal_handles[i] = to_wddm2_monitored_fence(signals[i].sync)->handle,
      signal_values[i] = vk_wddm2_monitored_fence_signal_value(&signals[i]);
   }

   NTSTATUS status = wddm_sync_transfer_many(device->sync, signal_handles,
      signal_values, signal_count, wait_handles, wait_values, wait_count);

   STACK_ARRAY_FINISH(wait_handles);
   STACK_ARRAY_FINISH(wait_values);
   STACK_ARRAY_FINISH(signal_handles);
   STACK_ARRAY_FINISH(signal_values);

   if (!NT_SUCCESS(status))
      vk_errorf(device, VK_ERROR_UNKNOWN, "WIN32 transfer/sync-only submit failed");

   return VK_SUCCESS;
}

const struct vk_sync_type vk_wddm2_monitored_fence_type = {
   .size = sizeof(struct vk_wddm2_monitored_fence),
   .features = VK_SYNC_FEATURE_BINARY |
               VK_SYNC_FEATURE_CPU_RESET |
               VK_SYNC_FEATURE_TIMELINE |
               VK_SYNC_FEATURE_GPU_WAIT |
               VK_SYNC_FEATURE_CPU_WAIT |
               VK_SYNC_FEATURE_CPU_SIGNAL |
               VK_SYNC_FEATURE_WAIT_ANY |
               VK_SYNC_FEATURE_WAIT_BEFORE_SIGNAL |
               VK_SYNC_FEATURE_GPU_MULTI_WAIT |
               VK_SYNC_FEATURE_WAIT_PENDING,
   .init = vk_wddm2_monitored_fence_init,
   .finish = vk_wddm2_monitored_fence_finish,
   .signal = vk_wddm2_monitored_fence_signal,
   .reset = vk_wddm2_monitored_fence_reset,
   .get_value = vk_wddm2_monitored_fence_get_value,
   .wait_many = vk_wddm2_monitored_fence_wait_many,
   .move = vk_wddm2_monitored_fence_move,
   .export_win32_handle = vk_wddm2_monitored_fence_export_opaque_win32_handle,
   .import_win32_handle = vk_wddm2_monitored_fence_import_opaque_win32_handle,
};
