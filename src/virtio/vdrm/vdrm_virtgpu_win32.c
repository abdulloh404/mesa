#include "vdrm.h"

#include "drm-uapi/virtgpu_drm.h"

#include "util/log.h"
#include "util/macros.h"
#include "util/sparse_array.h"
#include "util/stack_array.h"
#include "util/u_math.h"

#include <windows.h>
#include <winddk_compat.h>
#include <d3dkmthk.h>
#include <d3dukmdt.h>

#include <vulkan/vulkan.h>

#include "virtio/virtio-gpu/virtio_wddm_uapi.h"
#include "wddm.h"

#ifndef DRM_FORMAT_MOD_INVALID
#define DRM_FORMAT_MOD_INVALID 0x00FFFFFFFFFFFFFF
#endif

#define SHMEM_SZ 0x4000
#define MAX_COMMAND_SIZE (4096 - 32)

struct virtgpu_bo_win32 {
    struct wddm_bo bo;
    uint32_t res_id;
    VIRTIO_WDDM_BlobFlag flags;
    void *mmap_ptr;
    uint64_t size;
};

struct virtgpu_hw_queue {
    struct wddm_hw_queue wddm;
    uint64_t pending_submission_value;
};

struct virtgpu_device_win32 {
   struct vdrm_device base;

   struct wddm_device *wddm;

   simple_mtx_t map_lock;

   struct virtgpu_bo_win32 shmem;

   struct {
      VIRTIO_WDDM_EngineRange graphics;
      VIRTIO_WDDM_EngineRange video_decode;
      VIRTIO_WDDM_EngineRange video_encode;
      VIRTIO_WDDM_EngineRange video_processing;
      VIRTIO_WDDM_EngineRange copy;
      VIRTIO_WDDM_EngineRange compute;
   } kmd_engines;

   struct wddm_exec_context_virtual ring_contexts[64];
   struct virtgpu_hw_queue ring_queues[64];
   uint32_t ring_engines[64];

   struct wddm_paging_queue paging;
   struct wddm_sync fence;
   uint64_t pending_value;

   struct wddm_sync submission_fence;
   uint64_t pending_submission_value;

   struct util_sparse_array bo_array;
};
DEFINE_CAST(vdrm_device, virtgpu_device_win32)

static NTSTATUS
map_alloc(struct virtgpu_device_win32 *vgdev, struct virtgpu_bo_win32 *bo)
{
   VIRTIO_WDDM_BlobMap blob_map = {
      .tag = VIRTIO_WDDM_ESCAPE_BLOB_MAP_TAG,
      .handle = bo->bo.allocation,
      .flags = 0,
   };

   NTSTATUS status = wddm_escape(vgdev->wddm, NULL, &blob_map, sizeof(blob_map));
   bo->mmap_ptr = blob_map.ptr.ptr;
   return status;
}

static NTSTATUS
unmap_alloc(struct virtgpu_device_win32 *vgdev, struct virtgpu_bo_win32 *bo)
{
   VIRTIO_WDDM_BlobMap blob_map = {
      .tag = VIRTIO_WDDM_ESCAPE_BLOB_MAP_TAG,
      .handle = bo->bo.allocation,
      .flags = VIRTIO_WDDM_BLOB_MAP_FLAGS_UNMAP,
      .ptr = {
          .ptr = bo->mmap_ptr,
      },
   };

   return wddm_escape(vgdev->wddm, NULL, &blob_map, sizeof(blob_map));
}

static NTSTATUS
resource_create_blob(struct virtgpu_device_win32 *vgdev, uint64_t blob_id,
                     bool nt_shared, struct vdrm_ccmd_req *req,
                     struct virtgpu_bo_win32 *blob_bo)
{
   blob_bo->size = align64(blob_bo->size, 4096);

   VIRTIO_WDDM_CreateAllocation alloc_priv = {
      .base.blob = {
         .tag = VIRTIO_WDDM_ALLOCATE_BLOB_TAG,
         .id = blob_id,
         .mem = VIRTIO_WDDM_BLOB_MEM_HOST3D,
         .flags = blob_bo->flags,
         .size = blob_bo->size,
      },
      .modifier = DRM_FORMAT_MOD_INVALID,
   };

   struct __attribute__((packed)) {
       VIRTIO_WDDM_CreateResource resource;
       VIRTIO_WDDM_CommandHeader hdr;
       uint8_t body[MAX_COMMAND_SIZE];
   } res_priv;
   res_priv.resource.tag = VIRTIO_WDDM_CREATE_RESOURCE_TAG;

   size_t res_priv_size = sizeof(res_priv.resource);

   if (req != NULL && req->len > 0) {
      assert(req->len <= MAX_COMMAND_SIZE);

      res_priv_size = sizeof(res_priv.resource) + sizeof(res_priv.hdr) + req->len;

      res_priv.hdr.id = VIRTIO_WDDM_COMMAND_ID_SUBMIT;
      res_priv.hdr.flags = 0;
      res_priv.hdr.ring = 0;
      res_priv.hdr.size = req->len;
      memcpy(res_priv.body, req, req->len);
   }

   bool is_shareable = !!(blob_bo->flags & VIRTIO_WDDM_BLOB_FLAG_SHAREABLE);

   struct wddm_bo_create_info create_info = {
      .res_priv = &res_priv,
      .res_priv_size = res_priv_size,
      .alloc_priv = &alloc_priv,
      .alloc_priv_size = sizeof(alloc_priv),

      .shared = is_shareable,
      .nt_shared = nt_shared,
   };

   NTSTATUS status = wddm_allocate_bo(vgdev->wddm, &create_info, &blob_bo->bo);
   if (!NT_SUCCESS(status))
      return status;

   if (alloc_priv.base.tag != VIRTIO_WDDM_ALLOCATE_BLOB_TAG)
      return STATUS_INVALID_PARAMETER;

   blob_bo->res_id = alloc_priv.res_id;
   blob_bo->size   = alloc_priv.base.blob.size;

   return STATUS_SUCCESS;
}

static NTSTATUS
make_resident(struct virtgpu_device_win32 *vgdev,
              struct virtgpu_bo_win32 *bo)
{
   uint64_t map_fence_value = 0, make_resident_fence_value = 0;
   NTSTATUS status = wddm_map_gpu_va(vgdev->wddm, &vgdev->paging,
                                     &bo->bo, bo->size, &map_fence_value);
   if (!NT_SUCCESS(status)) {
      mesa_loge("failed to map va: 0x%08lx", status);
      return status;
   }

   status = wddm_make_resident(vgdev->wddm, &vgdev->paging,
                               &bo->bo, &make_resident_fence_value);
   if (!NT_SUCCESS(status)) {
      mesa_loge("failed to make resident: 0x%08lx", status);
      return status;
   }

   uint64_t paging_fence_value =
      MAX2(map_fence_value, make_resident_fence_value);

   if (status == STATUS_PENDING || paging_fence_value > 0) {
      status = wddm_wait_syncs_from_cpu(vgdev->wddm, 1,
         &vgdev->paging.paging_fence.handle, &paging_fence_value, false, 0);
      if (!NT_SUCCESS(status)) {
         mesa_loge("failed to wait for paging fence: 0x%08lx", status);
         return status;
      }
   }
   return status;
}

/* ------------------------------------------------------------------------ */
/* Ring queue / execbuf                                                     */
/* ------------------------------------------------------------------------ */

static void
push_max_syncobj_point(uint32_t *syncobjs, uint64_t *points,
                       uint32_t *count, uint32_t capacity,
                       uint32_t syncobj, uint64_t point)
{
   for (size_t i = 0; i < *count; i++) {
      if (syncobjs[i] == syncobj) {
         points[i] = MAX2(points[i], point);
         return;
      }
   }
   assert(capacity >= *count + 1);
   syncobjs[*count] = syncobj;
   points[*count] = point;
   *count += 1;
}

static int
create_ring_queue(struct virtgpu_device_win32 *vgdev, int ring)
{
   NTSTATUS status;

   struct wddm_exec_context_virtual *context = &vgdev->ring_contexts[ring];
   struct virtgpu_hw_queue *hw_queue = &vgdev->ring_queues[ring];

   struct wddm_node_info node_info = {
      .ordinal = vgdev->ring_engines[ring],
   };

   struct wddm_context_create_info context_info = {
      .node = &node_info,
      .hw_queue = true,
      .sync_only = false,
      .disable_gpu_timeout = false,
   };

   status = wddm_create_context_virtual(vgdev->wddm, &context_info, context);
   if (!NT_SUCCESS(status)) {
      mesa_loge("could not create context for ring %d: 0x%lx", ring, status);
      return -EINVAL;
   }

   struct wddm_hw_queue_create_info queue_info = {
      .disable_gpu_timeout = false,
   };

   status =
      wddm_create_hw_queue(vgdev->wddm, context, &queue_info, &hw_queue->wddm);
   if (!NT_SUCCESS(status)) {
      mesa_loge("could not create hw queue for ring %d: 0x%lx", ring, status);
      return -EINVAL;
   }

   return 0;
}

static int
virtgpu_execbuf_locked(struct vdrm_device *vdev, struct vdrm_execbuf_params *p,
                       void *command, unsigned size)
{
   struct virtgpu_device_win32 *vgdev = to_virtgpu_device_win32(vdev);
   int ret = 0;
   NTSTATUS status;

   struct wddm_exec_context_virtual *context = &vgdev->ring_contexts[p->ring_idx];
   struct virtgpu_hw_queue *hw_queue = &vgdev->ring_queues[p->ring_idx];

   if (context->kmt == 0) {
      ret = create_ring_queue(vgdev, p->ring_idx);
      if (ret < 0)
         goto err_queue;
   }

   assert(context->kmt != 0);
   assert(hw_queue->wddm.kmt != 0);

   simple_mtx_assert_locked(&vdev->eb_lock);

   // TODO: p->num_handles > 0 requires special handling for these handles.
   assert(p->num_handles == 0);

   const uint32_t syncobjs_capacity =
      MAX2(p->num_in_syncobjs, p->num_out_syncobjs) +
      (p->has_in_fence_fd || p->needs_out_fence_fd ? 1 : 0) + 1;

   STACK_ARRAY(uint32_t, syncobjs, syncobjs_capacity);
   STACK_ARRAY(uint64_t, points, syncobjs_capacity);

   uint32_t num_in_syncobjs = 0;

   for (size_t i = 0; i < p->num_in_syncobjs; i++) {
      assert(p->in_syncobjs[i].flags == 0);
      push_max_syncobj_point(syncobjs, points, &num_in_syncobjs,
         syncobjs_capacity, p->in_syncobjs[i].handle,
         MAX2(p->in_syncobjs[i].point, 1));
   }

   if (p->has_in_fence_fd) {
      push_max_syncobj_point(syncobjs, points, &num_in_syncobjs,
         syncobjs_capacity, vgdev->fence.handle, p->fence_fd);
   }

   /* Host expects that submitted seqnos are strictly increasing, so we need to
    * insert a guest GPU wait to ensure that guest sends request with seqno n+1
    * only when n is submitted */
   push_max_syncobj_point(syncobjs, points, &num_in_syncobjs, syncobjs_capacity,
      vgdev->submission_fence.handle, vgdev->pending_submission_value);

   if (num_in_syncobjs > 0) {
      status = wddm_submit_wait_syncs_to_hw_queue(vgdev->wddm, &hw_queue->wddm,
         num_in_syncobjs, syncobjs, points);
      if (!NT_SUCCESS(status)) {
         mesa_loge("FAKE wait from gpu failed: 0x%lx", status);
         ret = -EINVAL;
         goto err;
      }
   }

   if (command != NULL && size > 0) {
      struct __attribute__((packed)) {
          VIRTIO_WDDM_SubmitCommand submit;
          VIRTIO_WDDM_CommandHeader hdr;
          uint8_t command[MAX_COMMAND_SIZE];
      } data;
      data.submit.tag = VIRTIO_WDDM_SUBMIT_COMMAND_VIRTUAL_TAG;

      VIRTIO_WDDM_CommandHeader *hdr = &data.hdr;
      hdr->id = VIRTIO_WDDM_COMMAND_ID_SUBMIT;
      hdr->flags = VIRTIO_WDDM_COMMAND_FLAG_RING_IDX;
      hdr->ring = p->ring_idx;
      hdr->size = size;
      assert(size <= MAX_COMMAND_SIZE);

      memcpy(data.command, command, size);
      assert(sizeof(data.submit) + sizeof(*hdr) + size <= 8192);

      uint64_t progress_fence_value = ++hw_queue->pending_submission_value;
      status = wddm_submit_command_to_hw_queue(vgdev->wddm, &hw_queue->wddm,
         progress_fence_value, vgdev->shmem.bo.gpu_va,
         size, &data, sizeof(data.submit) + sizeof(*hdr) + size, p->num_handles,
         p->handles);
      if (!NT_SUCCESS(status)) {
         mesa_loge("submit failed: 0x%lx", status);
         ret = -EINVAL;
         goto err;
      }
   }

   uint64_t submission_fence_value = ++vgdev->pending_submission_value;
   status = wddm_submit_signal_syncs_to_hw_queue(vgdev->wddm, &hw_queue->wddm,
      1, &vgdev->submission_fence.handle, &submission_fence_value,
      /* rewind */ false, /* signal at submission */ true);
   if (!NT_SUCCESS(status)) {
      mesa_loge("submission signal from gpu failed: 0x%lx", status);
      ret = -EINVAL;
      goto err;
   }

   uint32_t num_out_syncobjs = 0;

   for (size_t i = 0; i < p->num_out_syncobjs; i++) {
      assert(p->out_syncobjs[i].flags == 0);
      push_max_syncobj_point(syncobjs, points, &num_out_syncobjs,
         syncobjs_capacity, p->out_syncobjs[i].handle,
         MAX2(p->out_syncobjs[i].point, 1));
   }

   if (p->needs_out_fence_fd) {
      p->fence_fd = ++vgdev->pending_value;
      push_max_syncobj_point(syncobjs, points, &num_out_syncobjs,
         syncobjs_capacity, vgdev->fence.handle, p->fence_fd);
   }

   uint32_t *out_syncobjs = syncobjs;
   uint64_t *out_points = points;
   while (num_out_syncobjs > 0) {
      uint32_t num_out_syncobjs_this_iter = MIN2(num_out_syncobjs, 32);
      status = wddm_submit_signal_syncs_to_hw_queue(vgdev->wddm, &hw_queue->wddm,
         num_out_syncobjs_this_iter, out_syncobjs, out_points,
         false, false);
      out_syncobjs += num_out_syncobjs_this_iter;
      out_points += num_out_syncobjs_this_iter;
      num_out_syncobjs -= num_out_syncobjs_this_iter;
      if (!NT_SUCCESS(status)) {
         mesa_loge("signal from gpu failed: 0x%lx", status);
         ret = -EINVAL;
         goto err;
      }
   }

err:
   STACK_ARRAY_FINISH(syncobjs);
   STACK_ARRAY_FINISH(points);
err_queue:
   errno = ret;
   return ret;
}

static void
virtgpu_wait_fence(struct vdrm_device *vdev, uintptr_t fence)
{
   uint64_t value = fence;
   struct virtgpu_device_win32 *vgdev = to_virtgpu_device_win32(vdev);

   wddm_wait_syncs_from_cpu(vgdev->wddm, 1, &vgdev->fence.handle, &value, false, 0);
}

static int
virtgpu_flush_locked(struct vdrm_device *vdev, uintptr_t *fencep)
{
   int ret;

   simple_mtx_assert_locked(&vdev->eb_lock);

   if (!vdev->reqbuf_len)
      return 0;

   struct vdrm_execbuf_params p = {
      .needs_out_fence_fd = !!fencep,
   };
   ret = virtgpu_execbuf_locked(vdev, &p, vdev->reqbuf, vdev->reqbuf_len);
   if (ret) {
      errno = ret;
      return ret;
   }

   vdev->reqbuf_len = 0;
   vdev->reqbuf_cnt = 0;

   if (fencep)
      *fencep = p.fence_fd;

   return 0;
}

static uint32_t
virtgpu_handle_to_res_id(struct vdrm_device *vdev, uint32_t handle)
{
   struct virtgpu_device_win32 *vgdev = to_virtgpu_device_win32(vdev);

   struct virtgpu_bo_win32 *bo = util_sparse_array_get(&vgdev->bo_array, handle);
   if (!bo) {
      mesa_loge("failed to find bo by handle 0x%x", handle);
      return 0;
   }

   return bo->res_id;
}

static uint32_t
virtgpu_bo_create(struct vdrm_device *vdev, size_t size, uint32_t blob_flags,
                  uint64_t blob_id, uint32_t blob_hints,
                  struct vdrm_ccmd_req *req)
{
   struct virtgpu_device_win32 *vgdev = to_virtgpu_device_win32(vdev);

   struct virtgpu_bo_win32 bo = {
       .flags = blob_flags,
       .size = size,
   };

   /* TODO: nt_shared must be a parameter */
   const bool nt_shared = false;
   NTSTATUS status = resource_create_blob(vgdev, blob_id, nt_shared, req, &bo);
   if (!NT_SUCCESS(status)) {
      mesa_loge("failed to allocate bo: 0x%lx", status);
      return 0;
   }

   status = make_resident(vgdev, &bo);
   if (!NT_SUCCESS(status)) {
      /* should not happen in general, but it's safe to continue regardless */
      mesa_loge("failed to make bo resident: 0x%lx", status);
   }

   struct virtgpu_bo_win32 *bo_ptr = util_sparse_array_get(&vgdev->bo_array, bo.bo.allocation);
   *bo_ptr = bo;

   return bo.bo.allocation;
}

static void *
virtgpu_bo_map(struct vdrm_device *vdev, uint32_t handle, size_t size, void *placed_addr)
{
   struct virtgpu_device_win32 *vgdev = to_virtgpu_device_win32(vdev);
   struct virtgpu_bo_win32 *bo = util_sparse_array_get(&vgdev->bo_array, handle);
   assert(bo);
   assert(!placed_addr);

   simple_mtx_lock(&vgdev->map_lock);
   if (bo->mmap_ptr != NULL) {
       simple_mtx_unlock(&vgdev->map_lock);
       return bo->mmap_ptr;
   }
   NTSTATUS status = map_alloc(vgdev, bo);
   simple_mtx_unlock(&vgdev->map_lock);
   if (!NT_SUCCESS(status)) {
      mesa_loge("failed to map bo res=0x%x, alloc=0x%x, id=%u: 0x%lx",
                bo->bo.resource.kmt.local, bo->bo.allocation, bo->res_id, status);
      return NULL;
   }

   return bo->mmap_ptr;
}

static inline int
virtgpu_bo_unmap(struct vdrm_device *vdev, uint32_t handle, void *addr, size_t size)
{
   struct virtgpu_device_win32 *vgdev = to_virtgpu_device_win32(vdev);
   struct virtgpu_bo_win32 *bo = util_sparse_array_get(&vgdev->bo_array, handle);
   assert(bo);
   assert(addr == bo->mmap_ptr);
   assert(align64(size, 4096) == bo->size);

   simple_mtx_lock(&vgdev->map_lock);
   NTSTATUS status = unmap_alloc(vgdev, bo);
   bo->mmap_ptr = NULL;
   simple_mtx_unlock(&vgdev->map_lock);
   if (!NT_SUCCESS(status)) {
      mesa_loge("failed to unmap bo alloc=0x%x, id=%u: 0x%lx",
                bo->bo.allocation, bo->res_id, status);
      return -1;
   }

   return 0;
}

static void
virtgpu_bo_close(struct vdrm_device *vdev, uint32_t handle)
{
   if (vdev->reqbuf_len) {
      simple_mtx_lock(&vdev->eb_lock);
      virtgpu_flush_locked(vdev, NULL);
      simple_mtx_unlock(&vdev->eb_lock);
   }

   struct virtgpu_device_win32 *vgdev = to_virtgpu_device_win32(vdev);
   struct virtgpu_bo_win32 *bo = util_sparse_array_get(&vgdev->bo_array, handle);
   assert(bo);

   struct wddm_bo wbo = bo->bo;
   memset(bo, 0, sizeof(*bo));

   NTSTATUS status = wddm_destroy_bo(vgdev->wddm, &wbo, false, false);
   if (!NT_SUCCESS(status)) {
      mesa_loge("failed to destroy resource: 0x%lx", status);
   }
}

#define FIND_OTHER(type)                              \
   if (other_start <= vgdev->kmd_engines.type.end) {  \
       other_start = vgdev->kmd_engines.type.end + 1; \
       other_count = 64 - other_start;                \
   }

static void
virtgpu_set_engine_types(struct vdrm_device *vdev, uint32_t num_engines,
                         const enum vdrm_engine_type *engines)
{
   struct virtgpu_device_win32 *vgdev = to_virtgpu_device_win32(vdev);

   assert(num_engines <= 64);

#define DEFINE_ENGINE_ALLOC(type) \
   uint8_t type##_index = 0; \
   uint8_t type##_count = vgdev->kmd_engines.type.end - vgdev->kmd_engines.type.start + 1; \

   DEFINE_ENGINE_ALLOC(graphics);
   DEFINE_ENGINE_ALLOC(video_decode);
   DEFINE_ENGINE_ALLOC(video_encode);
   DEFINE_ENGINE_ALLOC(video_processing);
   DEFINE_ENGINE_ALLOC(copy);
   DEFINE_ENGINE_ALLOC(compute);

#undef DEFINE_ENGINE_ALLOC

   uint8_t other_start = 0, other_index = 0, other_count = 0;

   FIND_OTHER(graphics);
   FIND_OTHER(video_decode);
   FIND_OTHER(video_encode);
   FIND_OTHER(video_processing);
   FIND_OTHER(copy);
   FIND_OTHER(compute);

   assert(other_start < 64);

   uint32_t i = 0;
   for (; i < num_engines; i++) {
      int engine_index = -1;

#define ENGINE_ALLOC_CASE(vdrm, type)                                     \
   case VDRM_ENGINE_TYPE_##vdrm:                                          \
      if (type##_index + 1 < type##_count) {                              \
         engine_index = vgdev->kmd_engines.type.start + (++type##_index); \
      }                                                                   \
      break;

      switch (engines[i]) {
         ENGINE_ALLOC_CASE(3D, graphics);
         ENGINE_ALLOC_CASE(VIDEO_DECODE, video_decode);
         ENGINE_ALLOC_CASE(VIDEO_ENCODE, video_encode);
         ENGINE_ALLOC_CASE(VIDEO_PROCESSING, video_processing);
         ENGINE_ALLOC_CASE(COPY, copy);
         ENGINE_ALLOC_CASE(COMPUTE, compute);
         default:
            break;
      }

#undef ENGINE_ALLOC_CASE

      if (engine_index < 0) {
         engine_index = other_start + other_index;
         if (other_index + 1 < other_count) other_index++;
      }

      assert(engine_index >= 0);

      vgdev->ring_engines[i] = engine_index;
   }

   assert(other_index < other_count);

   for (; i < ARRAY_SIZE(vgdev->ring_engines); i++) {
      vgdev->ring_engines[i] = other_start + other_index;
      if (other_index + 1 < other_count) other_index++;
   }
}

static void
virtgpu_close(struct vdrm_device *vdev)
{
   struct virtgpu_device_win32 *vgdev = to_virtgpu_device_win32(vdev);

   NTSTATUS status =
      wddm_destroy_bo(vgdev->wddm, &vgdev->shmem.bo, false, false);
   if (!NT_SUCCESS(status)) {
      mesa_loge("failed to destroy shmem: 0x%lx", status);
   }

   status = wddm_destroy_paging_queue(vgdev->wddm, &vgdev->paging);
   if (!NT_SUCCESS(status)) {
      mesa_loge("failed to destroy paging queue: 0x%lx", status);
   }

   for (uint32_t i = 0; i < ARRAY_SIZE(vgdev->ring_queues); i++) {
      if (vgdev->ring_queues[i].wddm.kmt == 0)
         continue;

      status = wddm_destroy_hw_queue(vgdev->wddm, &vgdev->ring_contexts[i],
                                     &vgdev->ring_queues[i].wddm);
      if (!NT_SUCCESS(status)) {
         mesa_loge("failed to destroy hw queue %u: 0x%lx", i, status);
      }
   }

   for (uint32_t i = 0; i < ARRAY_SIZE(vgdev->ring_contexts); i++) {
      if (vgdev->ring_contexts[i].kmt == 0)
         continue;

      status = wddm_destroy_context_virtual(vgdev->wddm, &vgdev->ring_contexts[i]);
      if (!NT_SUCCESS(status)) {
         mesa_loge("failed to destroy context %u: 0x%lx", i, status);
      }
   }

   wddm_destroy_sync(vgdev->wddm, &vgdev->fence);
   wddm_destroy_sync(vgdev->wddm, &vgdev->submission_fence);

   util_sparse_array_finish(&vgdev->bo_array);

   simple_mtx_destroy(&vgdev->map_lock);
   simple_mtx_destroy(&vgdev->base.eb_lock);
   simple_mtx_destroy(&vgdev->base.rsp_lock);

   memset(vgdev, 0, sizeof(*vgdev));
}

static const struct vdrm_device_funcs funcs = {
   .flush_locked = virtgpu_flush_locked,
   .wait_fence = virtgpu_wait_fence,
   .execbuf_locked = virtgpu_execbuf_locked,
   .handle_to_res_id = virtgpu_handle_to_res_id,
   .bo_create = virtgpu_bo_create,
   .bo_map = virtgpu_bo_map,
   .bo_unmap = virtgpu_bo_unmap,
   .bo_close = virtgpu_bo_close,
   .set_engine_types = virtgpu_set_engine_types,
   .close = virtgpu_close,
};

static NTSTATUS
get_caps(struct wddm_device *wddm,
         struct virgl_renderer_capset_drm *capset)
{
   struct __attribute__((packed)) {
       VIRTIO_WDDM_Capset capset;
       uint8_t data[sizeof(*capset)];
   } capset_priv = {
      .capset = {
         .tag = VIRTIO_WDDM_ESCAPE_CAPSET_TAG,
         .capset_id = VIRTIO_WDDM_CAPSET_ID_DRM,
         .version = 0,
      },
   };

   NTSTATUS status = wddm_escape(wddm, NULL, &capset_priv, sizeof(capset_priv));
   if (!NT_SUCCESS(status))
      return status;
   memcpy(capset, capset_priv.data, sizeof(*capset));

   return status;
}

static NTSTATUS
set_context(struct wddm_device *wddm)
{
   VIRTIO_WDDM_ContextInit ctx_init = {
      .tag = VIRTIO_WDDM_ESCAPE_CONTEXT_INIT_TAG,
      .capset_id = VIRTIO_WDDM_CAPSET_ID_DRM,
      .num_rings = 64,
      .debug_name = "vdrm-win32",
   };

   return wddm_escape(wddm, NULL, &ctx_init, sizeof(ctx_init));
}

static NTSTATUS
init_shmem(struct virtgpu_device_win32 *vgdev)
{
   vgdev->shmem.flags = VIRTIO_WDDM_BLOB_FLAG_MAPPABLE;
   vgdev->shmem.size = SHMEM_SZ;

   NTSTATUS status = resource_create_blob(vgdev, 0, false, NULL, &vgdev->shmem);
   if (!NT_SUCCESS(status)) {
      mesa_logi("failed to allocate shmem buffer: 0x%lx", status);
      return status;
   }

   status = make_resident(vgdev, &vgdev->shmem);
   if (!NT_SUCCESS(status)) {
      wddm_destroy_bo(vgdev->wddm, &vgdev->shmem.bo, false, false);
      mesa_logi("failed to make shmem buffer resident: 0x%lx", status);
      return status;
   }

   simple_mtx_lock(&vgdev->map_lock);
   status = map_alloc(vgdev, &vgdev->shmem);
   simple_mtx_unlock(&vgdev->map_lock);

   if (!NT_SUCCESS(status)) {
      wddm_destroy_bo(vgdev->wddm, &vgdev->shmem.bo, false, false);
      mesa_logi("failed to map shmem buffer: 0x%lx", status);
      return status;
   }

   vgdev->base.shmem = (void *) vgdev->shmem.mmap_ptr;

   uint32_t offset = vgdev->base.shmem->rsp_mem_offset;
   vgdev->base.rsp_mem_len = SHMEM_SZ - offset;
   vgdev->base.rsp_mem = &((uint8_t *)vgdev->base.shmem)[offset];

   return STATUS_SUCCESS;
}

struct vdrm_device *
vdrm_virtgpu_connect_win32(struct wddm_device *device, uint32_t context_type)
{
   struct virgl_renderer_capset_drm caps;
   struct virtgpu_device_win32 *vgdev = NULL;
   NTSTATUS status;

   VIRTIO_WDDM_AdapterInfo adapter_info = { 0 };
   status = wddm_query_adapter_info(wddm_device_get_adapter(device),
                                    &adapter_info, sizeof(adapter_info));
   if (!NT_SUCCESS(status))
      return NULL;

   /* If a wrong adapter is opened or the context type does not match, return
    * silently. This does not indicate anything is wrong, just that we're trying
    * to probe the wrong driver. */
   if (adapter_info.tag != VIRTIO_WDDM_ADAPTER_INFO_TAG ||
       (adapter_info.capset_mask & VIRTIO_WDDM_CAPSET_MASK_DRM) == 0 ||
       adapter_info.drm_context != context_type)
      return NULL;

   status = get_caps(device, &caps);
   if (!NT_SUCCESS(status)) {
      mesa_logi("could not get caps: 0x%lx", status);
      return NULL;
   }

   if (caps.context_type != context_type)
      return NULL;

   status = set_context(device);
   if (!NT_SUCCESS(status)) {
      mesa_logi("could not set context type: 0x%lx", status);
      return NULL;
   }

   vgdev = calloc(1, sizeof(*vgdev));
   if (!vgdev)
      return NULL;

   vgdev->wddm = device;

#define ENGINE_COPY(type) \
   vgdev->kmd_engines.type = adapter_info.type

   ENGINE_COPY(graphics);
   ENGINE_COPY(video_decode);
   ENGINE_COPY(video_encode);
   ENGINE_COPY(video_processing);
   ENGINE_COPY(copy);
   ENGINE_COPY(compute);

#undef ENGINE_COPY

   status = wddm_create_paging_queue(vgdev->wddm, &vgdev->paging);
   if (!NT_SUCCESS(status)) {
      mesa_logi("could not create paging queue: 0x%lx", status);
      goto err;
   }

   uint8_t other_start = 0, ASSERTED other_count = 0;
   FIND_OTHER(graphics);
   FIND_OTHER(video_decode);
   FIND_OTHER(video_encode);
   FIND_OTHER(video_processing);
   FIND_OTHER(copy);
   FIND_OTHER(compute);

   assert(other_start < 64);
   assert(other_count > 0);
   vgdev->ring_engines[0] = other_start;

   if (create_ring_queue(vgdev, 0) < 0)
      goto err;

   util_sparse_array_init(&vgdev->bo_array, sizeof(struct virtgpu_bo_win32), 1024);

   struct wddm_sync_create_info sync_info = {
      .initial_value = 0,
      .shared = false,
      .gpu_access = false,
   };

   status = wddm_create_sync(vgdev->wddm, &sync_info, &vgdev->fence);
   if (!NT_SUCCESS(status)) {
      mesa_logi("could not create context fence: 0x%lx", status);
      goto err;
   }

   status = wddm_create_sync(vgdev->wddm, &sync_info, &vgdev->submission_fence);
   if (!NT_SUCCESS(status)) {
      mesa_logi("could not create submission fence: 0x%lx", status);
      goto err;
   }

   simple_mtx_init(&vgdev->base.rsp_lock, mtx_plain);
   simple_mtx_init(&vgdev->base.eb_lock, mtx_plain);
   simple_mtx_init(&vgdev->map_lock, mtx_plain);

   status = init_shmem(vgdev);
   if (!NT_SUCCESS(status))
      goto err;

   vgdev->base.caps = caps;
   vgdev->base.funcs = &funcs;

   return &vgdev->base;

err:
   if (vgdev)
      free(vgdev);
   return NULL;
}
