#include "util/log.h"
#include "util/macros.h"
#include "util/sparse_array.h"
#include "util/stack_array.h"
#include "util/u_sync_provider.h"

#define WIN32_NO_STATUS
#include <windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>

#include <winddk_compat.h>
#include <d3dkmthk.h>
#include <d3dukmdt.h>

#include "wddm.h"
#include "wddm_sync_provider.h"

#ifndef DRM_SYNCOBJ_CREATE_SIGNALED
#define DRM_SYNCOBJ_CREATE_SIGNALED (1 << 0)
#endif

static int
wddm_sync_create(struct util_sync_provider *p, uint32_t flags, uint32_t *handle)
{
   struct wddm_sync_provider *sp = (struct wddm_sync_provider *)p;

   bool is_signaled = !!(flags & DRM_SYNCOBJ_CREATE_SIGNALED);
   assert((flags & ~DRM_SYNCOBJ_CREATE_SIGNALED) == 0);

   struct wddm_sync_create_info create_info = {
      .initial_value = is_signaled ? 1 : 0,
      .shared = true,
      .gpu_access = false,
   };
   struct wddm_sync sync = {};

   NTSTATUS status = wddm_create_sync(sp->device, &create_info, &sync);
   if (!NT_SUCCESS(status)) {
      mesa_loge("could not create fence: 0x%lx", status);
      return -EINVAL;
   }

   *handle = sync.handle;
   return 0;
}

static int
wddm_sync_destroy(struct util_sync_provider *p, uint32_t handle)
{
   struct wddm_sync_provider *sp = (struct wddm_sync_provider *)p;

   struct wddm_sync sync = {
      .handle = handle,
   };
   NTSTATUS status = wddm_destroy_sync(sp->device, &sync);
   if (!NT_SUCCESS(status)) {
      mesa_loge("could not destroy fence: 0x%lx", status);
      return -EINVAL;
   }
   return 0;
}

static int
wddm_sync_handle_to_fd(struct util_sync_provider *p, uint32_t handle, int *out_obj_fd)
{
   UNREACHABLE("TODO: D3DKMTCreateSyncFile");
   return -EINVAL;
}

static int
wddm_sync_fd_to_handle(struct util_sync_provider *p, int obj_fd, uint32_t *handle)
{
   UNREACHABLE("TODO: D3DKMTOpenSyncObjectFromSyncFile");
   return -EINVAL;
}

static int
wddm_sync_import_sync_file(struct util_sync_provider *p, uint32_t handle, int sync_file_fd)
{
   UNREACHABLE("wddm_sync_import_sync_file cannot be implemented for Windows");
   return -EINVAL;
}

static int
wddm_sync_export_sync_file(struct util_sync_provider *p, uint32_t handle, int *out_sync_file_fd)
{
   UNREACHABLE("wddm_sync_export_sync_file cannot be implemented for Windows");
   return -EINVAL;
}

static int
wddm_sync_timeline_signal(struct util_sync_provider *p, const uint32_t *handles,
                          uint64_t *points, uint32_t num_handles)
{
   struct wddm_sync_provider *sp = (struct wddm_sync_provider *)p;

   NTSTATUS status = wddm_signal_syncs_from_cpu(sp->device, num_handles,
                                                handles, points, true);
   if (!NT_SUCCESS(status)) {
      mesa_loge("could not timeline_signal fence: 0x%lx", status);
      return -EINVAL;
   }
   return 0;
}

#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"

static int
wddm_sync_signal(struct util_sync_provider *p, const uint32_t *handles, unsigned num_handles)
{
   STACK_ARRAY(uint64_t, values, num_handles);
   for (uint32_t i = 0; i < num_handles; i++) values[i] = 1;
   int r = wddm_sync_timeline_signal(p, handles, values, num_handles);
   STACK_ARRAY_FINISH(values);
   return r;
}

static int
wddm_sync_reset(struct util_sync_provider *p, const uint32_t *handles, unsigned num_handles)
{
   STACK_ARRAY(uint64_t, values, num_handles);
   for (uint32_t i = 0; i < num_handles; i++) values[i] = 0;
   int r = wddm_sync_timeline_signal(p, handles, values, num_handles);
   STACK_ARRAY_FINISH(values);
   return r;
}

#pragma GCC diagnostic pop

static int
wddm_sync_timeline_wait(struct util_sync_provider *p, uint32_t *handles, uint64_t *points,
                        unsigned num_handles, int64_t timeout_nsec, unsigned flags,
                        uint32_t *first_signaled)
{
   struct wddm_sync_provider *sp = (struct wddm_sync_provider *)p;

   if (timeout_nsec == 0)
      return -ETIME;

   assert(flags == 0);
   assert(timeout_nsec == INT64_MAX);

   NTSTATUS status = wddm_wait_syncs_from_cpu(sp->device, num_handles,
                                              handles, points, false, 0);
   if (!NT_SUCCESS(status)) {
      mesa_loge("could not wait from cpu: 0x%lx", status);
      return -EINVAL;
   }
   return 0;
}

static int
wddm_sync_wait(struct util_sync_provider *p, uint32_t *handles, unsigned num_handles,
               int64_t timeout_nsec, unsigned flags, uint32_t *first_signaled)
{
   STACK_ARRAY(uint64_t, values, num_handles);
   for (uint32_t i = 0; i < num_handles; i++) values[i] = 1;
   int r = wddm_sync_timeline_wait(p, handles, values, num_handles,
                                  timeout_nsec, flags, first_signaled);
   STACK_ARRAY_FINISH(values);
   return r;
}

static int
wddm_sync_query(struct util_sync_provider *p, uint32_t *handles, uint64_t *points,
                uint32_t handle_count, uint32_t flags)
{
   struct wddm_sync_provider *sp = (struct wddm_sync_provider *)p;
   assert(flags == 0);

   for (uint32_t i = 0; i < handle_count; i++) {
      struct wddm_sync *sync = wddm_lookup_sync(sp->device, handles[i]);
      points[i] = p_atomic_read(sync->value_map);
   }
   return 0;
}

static int
wddm_sync_transfer(struct util_sync_provider *p, uint32_t dst_handle, uint64_t dst_point,
                   uint32_t src_handle, uint64_t src_point, uint32_t flags)
{
   assert(flags == 0);

   if (!wddm_sync_transfer_many(p, &dst_handle, &dst_point, 1, &src_handle,
                                &src_point, 1))
      return -EINVAL;

   return 0;
}

static void
wddm_sync_finalize(struct util_sync_provider *p)
{
   free(p);
}

static struct util_sync_provider *
wddm_sync_clone(struct util_sync_provider *p)
{
   struct wddm_sync_provider *sp = (struct wddm_sync_provider *)p;
   return util_sync_provider_wddm(sp->device);
}

struct util_sync_provider *
util_sync_provider_wddm(struct wddm_device *device)
{
   struct wddm_sync_provider *sp = calloc(1, sizeof(*sp));
   if (!sp)
      return NULL;

   sp->base = (struct util_sync_provider) {
      .create = wddm_sync_create,
      .destroy = wddm_sync_destroy,
      .handle_to_fd = wddm_sync_handle_to_fd,
      .fd_to_handle = wddm_sync_fd_to_handle,
      .import_sync_file = wddm_sync_import_sync_file,
      .export_sync_file = wddm_sync_export_sync_file,
      .wait = wddm_sync_wait,
      .reset = wddm_sync_reset,
      .signal = wddm_sync_signal,
      .timeline_signal = wddm_sync_timeline_signal,
      .timeline_wait = wddm_sync_timeline_wait,
      .query = wddm_sync_query,
      .transfer = wddm_sync_transfer,
      .finalize = wddm_sync_finalize,
      .clone = wddm_sync_clone,
   };
   sp->device = device;

   return &sp->base;
}

bool
util_sync_is_wddm(struct util_sync_provider *sync)
{
   return sync->create == wddm_sync_create;
}

bool
wddm_sync_transfer_many(struct util_sync_provider *p,
                        uint32_t *dst_handles, uint64_t *dst_points, uint32_t num_dst_handles,
                        uint32_t *src_handles, uint64_t *src_points, uint32_t num_src_handles)
{
   struct wddm_sync_provider *sp = (struct wddm_sync_provider *)p;

   struct wddm_node_info node_info = {
      /* Node ordinal should not matter for sync-only contexts */
      .ordinal = 1,
   };

   struct wddm_context_create_info context_info = {
      .node = &node_info,
      .sync_only = true,
   };

   struct wddm_exec_context_virtual ctx = {};
   NTSTATUS status = wddm_create_context_virtual(sp->device, &context_info, &ctx);
   if (!NT_SUCCESS(status))
      return false;

   if (num_src_handles > 0) {
      status = wddm_wait_syncs_from_gpu(sp->device, &ctx, num_src_handles, src_handles, src_points);
      if (!NT_SUCCESS(status)) {
         wddm_destroy_context_virtual(sp->device, &ctx);
         return false;
      }
   }

   if (num_dst_handles > 0) {
      status = wddm_signal_syncs_from_gpu(sp->device, &ctx, num_dst_handles, dst_handles, dst_points, false, false);
      if (!NT_SUCCESS(status)) {
         wddm_destroy_context_virtual(sp->device, &ctx);
         return false;
      }
   }

   wddm_destroy_context_virtual(sp->device, &ctx);
   return true;
}
