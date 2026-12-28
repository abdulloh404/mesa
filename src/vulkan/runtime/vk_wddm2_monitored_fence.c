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

#include <assert.h>
#include <inttypes.h>

#include "util/os_time.h"
#include "util/u_atomic.h"

/* Windows headers conflict with Wayland and XLib headers */
#undef VK_USE_PLATFORM_WAYLAND_KHR
#undef VK_USE_PLATFORM_XLIB_KHR
#undef VK_USE_PLATFORM_XLIB_XRANDR_EXT

#include "vk_async_event.h"
#include "vk_device.h"
#include "vk_log.h"
#include "vk_util.h"

/* Windows headers need to be included dead last because they have lots of
 * #defines which may mess with other included headers.
 */
#include "vk_wddm2_dispatch_table.h"
#include "d3dkmthk.h"

static struct vk_wddm2_monitored_fence *
to_wddm2_monitored_fence(struct vk_sync *sync)
{
   assert(vk_sync_type_is_wddm2_monitored_fence(sync->type));
   return container_of(sync, struct vk_wddm2_monitored_fence, base);
}

static VkResult
NTSTATUS_to_VkResult(struct vk_device *device,
                     NTSTATUS status)
{
   switch (status) {
   case STATUS_SUCCESS:
      return VK_SUCCESS;
   case STATUS_NO_MEMORY:
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   case STATUS_DEVICE_REMOVED:
      return vk_device_set_lost(device, "Received STATUS_DEVICE_REMOVED");
   default:
      return vk_errorf(device, VK_ERROR_UNKNOWN,
                       "Unknown NTSTATUS: 0x%08" PRIx32, (uint32_t)status);
   }
}

static void
vk_wddm2_monitored_fence_finish(struct vk_device *device,
                                struct vk_sync *sync)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);

#ifdef _WIN32
   if (fence->shared_handle) {
      ASSERTED BOOL ok = CloseHandle(fence->shared_handle);
      assert(ok);
   }
#endif

   const D3DKMT_DESTROYSYNCHRONIZATIONOBJECT destroy = {
      .hSyncObject = fence->handle,
   };
   ASSERTED NTSTATUS status = WDDM2_DISPATCH(DestroySynchronizationObject(&destroy));
   assert(NT_SUCCESS(status));
}

static VkResult
vk_wddm2_monitored_fence_init(struct vk_device *device,
                              struct vk_sync *sync,
                              uint64_t initial_value)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);
   NTSTATUS status;

   /* Exportable syncs (VK_SYNC_IS_SHAREABLE) need a shared kernel object to
    * get an NT handle.
    */
   const bool shareable =
      (sync->flags & (VK_SYNC_IS_SHAREABLE | VK_SYNC_IS_SHARED)) != 0;

   D3DKMT_CREATESYNCHRONIZATIONOBJECT2 create = {
      .hDevice = device->wddm2_handle,
      .Info = {
         .Type = D3DDDI_MONITORED_FENCE,
         .Flags = {
            .Shared = shareable,
            .NtSecuritySharing = shareable,
            /* NoGPUAccess = false maps the fence value into the GPU virtual
             * address space (FenceValueGPUVirtualAddress), and its storage
             * width then depends on the adapter's caps: it's only guaranteed
             * to be 64-bit with NoGPUAccess = true, which restricts the fence
             * to packet-based signals and waits (see d3dukmdt.h).
             */
            .NoGPUAccess = false,
         },
         .MonitoredFence = {
            .InitialFenceValue = initial_value,
            .EngineAffinity = 1,
         },
      },
   };
   status = WDDM2_DISPATCH(CreateSynchronizationObject2(&create));
   if (unlikely(!NT_SUCCESS(status)))
      return NTSTATUS_to_VkResult(device, status);

   fence->handle = create.hSyncObject;
   fence->value_map = create.Info.MonitoredFence.FenceValueCPUVirtualAddress;

#ifdef _WIN32
   if (shareable) {
      OBJECT_ATTRIBUTES oa = { sizeof(OBJECT_ATTRIBUTES) };
      status = WDDM2_DISPATCH(ShareObjects(1, &fence->handle, &oa,
                                           D3DDDI_SYNC_OBJECT_ALL_ACCESS,
                                           &fence->shared_handle));
      if (unlikely(!NT_SUCCESS(status))) {
         fence->shared_handle = NULL;
         vk_wddm2_monitored_fence_finish(device, sync);
         return NTSTATUS_to_VkResult(device, status);
      }
   }
#endif

   return VK_SUCCESS;
}

static VkResult
vk_wddm2_monitored_fence_signal(struct vk_device *device,
                                struct vk_sync *sync,
                                uint64_t value)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);

   value = vk_wddm2_monitored_fence_value(sync, value);
   assert(value > p_atomic_read(fence->value_map));

   /* value is greater than the current fence value, but it can be lower than
    * a GPU signal that is already queued behind a wait for this one (wait
    * before signal).  dxgkrnl compares the value against the queued signals
    * and rejects such a signal as a rewind unless AllowFenceRewind is set.
    */
   const D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU signal = {
      .hDevice = device->wddm2_handle,
      .ObjectCount = 1,
      .ObjectHandleArray = &fence->handle,
      .FenceValueArray = &value,
      .Flags = {
         .AllowFenceRewind = true,
      },
   };
   NTSTATUS status = WDDM2_DISPATCH(SignalSynchronizationObjectFromCpu(&signal));
   if (unlikely(!NT_SUCCESS(status)))
      return NTSTATUS_to_VkResult(device, status);

   return VK_SUCCESS;
}

static VkResult
vk_wddm2_monitored_fence_reset(struct vk_device *device,
                               struct vk_sync *sync)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);
   const uint64_t value = 0;

   assert(!(sync->flags & VK_SYNC_IS_TIMELINE));

   const D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU signal = {
      .hDevice = device->wddm2_handle,
      .ObjectCount = 1,
      .ObjectHandleArray = &fence->handle,
      .FenceValueArray = &value,
      .Flags = {
         .AllowFenceRewind = true,
      },
   };
   NTSTATUS status = WDDM2_DISPATCH(SignalSynchronizationObjectFromCpu(&signal));
   if (unlikely(!NT_SUCCESS(status)))
      return NTSTATUS_to_VkResult(device, status);

   return VK_SUCCESS;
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
vk_wddm2_monitored_fence_wait_many(struct vk_device *device,
                                   uint32_t wait_count,
                                   const struct vk_sync_wait *waits,
                                   enum vk_sync_wait_flags wait_flags,
                                   uint64_t abs_timeout_ns)
{
   VkResult result = VK_SUCCESS;
   NTSTATUS status;

   /* Quick poll all the fences ourselves.  We may not have to call into the
    * kernel at all.
    */
   uint32_t ready = 0;
   for (uint32_t i = 0; i < wait_count; i++) {
      struct vk_wddm2_monitored_fence *fence =
         to_wddm2_monitored_fence(waits[i].sync);

      if (p_atomic_read(fence->value_map) >=
          vk_wddm2_monitored_fence_value(waits[i].sync, waits[i].wait_value))
         ready++;
   }
   if (ready == wait_count || ((wait_flags & VK_SYNC_WAIT_ANY) && ready > 0))
      return VK_SUCCESS;

   if (abs_timeout_ns == 0)
      return VK_TIMEOUT;

   /* The kernel waits for at most D3DDDI_MAX_OBJECT_WAITED_ON objects at
    * once.  With more fences, a wait for all of them waits for each chunk in
    * turn, and a wait for any of them polls the fence values.
    */
   if (wait_count > D3DDDI_MAX_OBJECT_WAITED_ON) {
      if (!(wait_flags & VK_SYNC_WAIT_ANY)) {
         for (uint32_t first = 0; first < wait_count; first += D3DDDI_MAX_OBJECT_WAITED_ON) {
            VkResult chunk_result = vk_wddm2_monitored_fence_wait_many(
               device, MIN2(wait_count - first, D3DDDI_MAX_OBJECT_WAITED_ON), waits + first, wait_flags,
               abs_timeout_ns);
            if (chunk_result != VK_SUCCESS)
               return chunk_result;
         }
         return VK_SUCCESS;
      }

      while (os_time_get_nano() < abs_timeout_ns) {
         for (uint32_t i = 0; i < wait_count; i++) {
            if (p_atomic_read(to_wddm2_monitored_fence(waits[i].sync)->value_map) >=
                vk_wddm2_monitored_fence_value(waits[i].sync, waits[i].wait_value))
               return vk_wddm2_check_device_status(device);
         }

         VkResult status_result = vk_wddm2_check_device_status(device);
         if (status_result != VK_SUCCESS)
            return status_result;

         os_time_sleep(100);
      }
      return VK_TIMEOUT;
   }

   if (abs_timeout_ns <= os_time_get_nano())
      return VK_TIMEOUT;

   /* Without an event, the kernel call only returns once the fences are
    * signaled, which is only right for infinite waits.
    */
   const bool use_event = abs_timeout_ns < INT64_MAX;

   HANDLE async_event = NULL;
   if (use_event) {
      result = vk_async_event_create(&async_event);
      if (unlikely(result != VK_SUCCESS))
         return result;
   }

   STACK_ARRAY(D3DKMT_HANDLE, handles, wait_count);
   STACK_ARRAY(uint64_t, wait_values, wait_count);

   for (uint32_t i = 0; i < wait_count; i++) {
      handles[i] = to_wddm2_monitored_fence(waits[i].sync)->handle;
      wait_values[i] = vk_wddm2_monitored_fence_value(waits[i].sync, waits[i].wait_value);
   }

   const D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU wait = {
      .hDevice = device->wddm2_handle,
      .ObjectCount = wait_count,
      .ObjectHandleArray = handles,
      .FenceValueArray = wait_values,
      .Flags = {
         .WaitAny = (wait_flags & VK_SYNC_WAIT_ANY) != 0,
      },
      .hAsyncEvent = async_event,
   };
   status = WDDM2_DISPATCH(WaitForSynchronizationObjectFromCpu(&wait));

   STACK_ARRAY_FINISH(handles);
   STACK_ARRAY_FINISH(wait_values);

   if (unlikely(!NT_SUCCESS(status))) {
      result = NTSTATUS_to_VkResult(device, status);
      goto out_close_event;
   }

   if (use_event) {
      result = vk_async_event_wait(async_event, abs_timeout_ns);
      if (result != VK_SUCCESS)
         goto out_close_event;
   }

   result = vk_wddm2_check_device_status(device);

out_close_event:
   if (use_event)
      vk_async_event_close(async_event);

   return result;
}

#ifdef _WIN32
static VkResult
vk_wddm2_monitored_fence_import_opaque_win32_handle(struct vk_device *device,
                                                    struct vk_sync *sync,
                                                    void *handle,
                                                    const wchar_t *name)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);
   bool shared = (sync->flags & VK_SYNC_IS_SHARED) != 0;
   NTSTATUS status;

   /* Vulkan allows importing by name, but that would need
    * D3DKMTOpenNtHandleFromName().
    */
   if (name != NULL || handle == NULL) {
      return vk_errorf(device, VK_ERROR_INVALID_EXTERNAL_HANDLE,
                       "Importing WDDM2 monitored fences requires a handle");
   }

   D3DKMT_OPENSYNCOBJECTFROMNTHANDLE2 open = {
      .hNtHandle = (HANDLE)handle,
      .hDevice = device->wddm2_handle,
      .Flags = {
         .Shared = shared,
         .NtSecuritySharing = shared,
         /* Fences created by init() and by D3D12 have GPU access, and the
          * kernel refuses to open a fence with GPU access as NoGPUAccess.
          */
         .NoGPUAccess = false,
      },
   };

   status = WDDM2_DISPATCH(OpenSyncObjectFromNtHandle2(&open));
   if (unlikely(!NT_SUCCESS(status))) {
      /* Anything but running out of memory or losing the device means that
       * the handle doesn't name a monitored fence this device can open.
       */
      if (status != STATUS_NO_MEMORY && status != STATUS_DEVICE_REMOVED) {
         return vk_errorf(device, VK_ERROR_INVALID_EXTERNAL_HANDLE,
                          "D3DKMTOpenSyncObjectFromNtHandle2 failed: 0x%08" PRIx32,
                          (uint32_t)status);
      }
      return NTSTATUS_to_VkResult(device, status);
   }

   /* Importing doesn't take ownership of the handle: the application closes
    * it.  Keep a duplicate to export.
    */
   HANDLE process = GetCurrentProcess();
   HANDLE shared_handle;
   if (!DuplicateHandle(process, (HANDLE)handle, process, &shared_handle, 0, FALSE,
                        DUPLICATE_SAME_ACCESS)) {
      const D3DKMT_DESTROYSYNCHRONIZATIONOBJECT destroy = {
         .hSyncObject = open.hSyncObject,
      };
      WDDM2_DISPATCH(DestroySynchronizationObject(&destroy));
      return vk_errorf(device, VK_ERROR_OUT_OF_HOST_MEMORY, "DuplicateHandle failed");
   }

   /* Replace the current payload with the imported one. */
   vk_wddm2_monitored_fence_finish(device, sync);

   fence->handle = open.hSyncObject;
   fence->shared_handle = shared_handle;
   fence->value_map = open.MonitoredFence.FenceValueCPUVirtualAddress;

   return VK_SUCCESS;
}

static VkResult
vk_wddm2_monitored_fence_export_opaque_win32_handle(struct vk_device *device,
                                                    struct vk_sync *sync,
                                                    void **handle)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);

   HANDLE process = GetCurrentProcess();
   BOOL ok = DuplicateHandle(process, fence->shared_handle,
                             process, (HANDLE *)handle, 0,
                             false, DUPLICATE_SAME_ACCESS);
   if (!ok) {
      return vk_errorf(device, VK_ERROR_UNKNOWN,
                       "DuplicateHandle failed: %lu", GetLastError());
   }

   return VK_SUCCESS;
}

static VkResult
vk_wddm2_monitored_fence_set_win32_export_params(struct vk_device *device,
                                                 struct vk_sync *sync,
                                                 const void *security_attributes,
                                                 uint32_t access,
                                                 const wchar_t *name)
{
   struct vk_wddm2_monitored_fence *fence = to_wddm2_monitored_fence(sync);
   const SECURITY_ATTRIBUTES *sa = security_attributes;

   /* Named handles are unsupported, for export as for import (which would
    * need D3DKMTOpenNtHandleFromName()).
    */
   if (name != NULL) {
      return vk_errorf(device, VK_ERROR_INVALID_EXTERNAL_HANDLE,
                       "Named WDDM2 monitored fence handles are unsupported");
   }

   /* Ignore access, like dzn: the handle always gets
    * D3DDDI_SYNC_OBJECT_ALL_ACCESS, and no access mask the application can
    * pass (e.g. GENERIC_ALL, or DXGI_SHARED_RESOURCE_READ |
    * DXGI_SHARED_RESOURCE_WRITE) grants more than that.  Without security
    * attributes, the handle init() shared is already right.
    */
   if (sa == NULL)
      return VK_SUCCESS;

   assert(fence->shared_handle != NULL);

   OBJECT_ATTRIBUTES oa = {
      .Length = sizeof(OBJECT_ATTRIBUTES),
      .Attributes = sa->bInheritHandle ? OBJ_INHERIT : 0,
      .SecurityDescriptor = sa->lpSecurityDescriptor,
   };
   HANDLE shared_handle;
   NTSTATUS status = WDDM2_DISPATCH(ShareObjects(1, &fence->handle, &oa,
                                                 D3DDDI_SYNC_OBJECT_ALL_ACCESS,
                                                 &shared_handle));
   if (unlikely(!NT_SUCCESS(status)))
      return NTSTATUS_to_VkResult(device, status);

   CloseHandle(fence->shared_handle);
   fence->shared_handle = shared_handle;

   return VK_SUCCESS;
}
#endif

const struct vk_sync_type vk_wddm2_monitored_fence_type = {
   .size = sizeof(struct vk_wddm2_monitored_fence),
   .features = VK_SYNC_FEATURE_TIMELINE |
               VK_SYNC_FEATURE_GPU_WAIT |
               VK_SYNC_FEATURE_CPU_WAIT |
               VK_SYNC_FEATURE_CPU_SIGNAL |
               VK_SYNC_FEATURE_WAIT_ANY |
               VK_SYNC_FEATURE_WAIT_BEFORE_SIGNAL |
               VK_SYNC_FEATURE_WAIT_PENDING,
   .init = vk_wddm2_monitored_fence_init,
   .finish = vk_wddm2_monitored_fence_finish,
   .signal = vk_wddm2_monitored_fence_signal,
   .get_value = vk_wddm2_monitored_fence_get_value,
   .wait_many = vk_wddm2_monitored_fence_wait_many,
#ifdef _WIN32
   .import_win32_handle = vk_wddm2_monitored_fence_import_opaque_win32_handle,
   .export_win32_handle = vk_wddm2_monitored_fence_export_opaque_win32_handle,
   .set_win32_export_params = vk_wddm2_monitored_fence_set_win32_export_params,
#endif
};

const struct vk_sync_type vk_wddm2_monitored_fence_binary_type = {
   .size = sizeof(struct vk_wddm2_monitored_fence),
   .features = VK_SYNC_FEATURE_BINARY |
               VK_SYNC_FEATURE_CPU_WAIT |
               VK_SYNC_FEATURE_CPU_RESET |
               VK_SYNC_FEATURE_CPU_SIGNAL |
               VK_SYNC_FEATURE_WAIT_ANY,
   .init = vk_wddm2_monitored_fence_init,
   .finish = vk_wddm2_monitored_fence_finish,
   .signal = vk_wddm2_monitored_fence_signal,
   .reset = vk_wddm2_monitored_fence_reset,
   .wait_many = vk_wddm2_monitored_fence_wait_many,
#ifdef _WIN32
   .import_win32_handle = vk_wddm2_monitored_fence_import_opaque_win32_handle,
   .export_win32_handle = vk_wddm2_monitored_fence_export_opaque_win32_handle,
   .set_win32_export_params = vk_wddm2_monitored_fence_set_win32_export_params,
#endif
};

VkResult
vk_wddm2_check_device_status(struct vk_device *device)
{
   NTSTATUS status;

   D3DKMT_GETDEVICESTATE get_state = {
      .hDevice = device->wddm2_handle,
      .StateType = D3DKMT_DEVICESTATE_EXECUTION,
   };
   status = WDDM2_DISPATCH(GetDeviceState(&get_state));
   if (unlikely(!NT_SUCCESS(status))) {
      return vk_errorf(device, VK_ERROR_UNKNOWN,
                       "D3DKMTGetDeviceState failed: 0x%08" PRIx32,
                       (uint32_t)status);
   }

   switch (get_state.ExecutionState) {
   case D3DKMT_DEVICEEXECUTION_ACTIVE:
      return VK_SUCCESS;
   case D3DKMT_DEVICEEXECUTION_RESET:
      return vk_device_set_lost(device, "Device was reset");
   case D3DKMT_DEVICEEXECUTION_HUNG:
      return vk_device_set_lost(device, "Device is hung");
   case D3DKMT_DEVICEEXECUTION_STOPPED:
      return vk_device_set_lost(device, "Device is stopped");
   case D3DKMT_DEVICEEXECUTION_ERROR_OUTOFMEMORY:
      return vk_device_set_lost(device, "Device ran out of memory");
   case D3DKMT_DEVICEEXECUTION_ERROR_DMAFAULT:
      return vk_device_set_lost(device, "Device DMA fault");
   case D3DKMT_DEVICEEXECUTION_ERROR_DMAPAGEFAULT: {
      get_state.StateType = D3DKMT_DEVICESTATE_PAGE_FAULT;
      status = WDDM2_DISPATCH(GetDeviceState(&get_state));
      if (unlikely(!NT_SUCCESS(status))) {
         return vk_errorf(device, VK_ERROR_UNKNOWN,
                          "D3DKMTGetDeviceState failed: 0x%08" PRIx32,
                          (uint32_t)status);
      }

      const D3DKMT_DEVICEPAGEFAULT_STATE fault = get_state.PageFaultState;
      if (fault.FaultedVirtualAddress) {
         return vk_device_set_lost(device, "Device page fault at 0x%" PRIx64,
                                   (uint64_t)fault.FaultedVirtualAddress);
      }

      return vk_device_set_lost(device, "Device page fault at unknown address");
   }
   default:
      return vk_device_set_lost(device, "Unknown device error");
   }
}
