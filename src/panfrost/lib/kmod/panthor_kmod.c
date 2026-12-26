/*
 * Copyright © 2026 NXP
 *
 * Copyright © 2023 Collabora, Ltd.
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <xf86drm.h>

#include "util/hash_table.h"
#include "util/libsync.h"
#include "util/macros.h"
#include "util/os_time.h"
#include "util/stack_array.h"
#include "util/simple_mtx.h"
#include "util/timespec.h"
#include "util/u_debug.h"
#include "util/vma.h"
#include "util/u_sync_provider.h"

#include "drm-uapi/dma-buf.h"
#include "drm-uapi/panthor_drm.h"

#include "pan_kmod_backend.h"
#include "pan_props.h"

/* Maximum kmod BO label length, including NUL-terminator */
#define PANTHOR_BO_LABEL_MAXLEN 4096

#define pan_dev_to_panthor_dev(dev) \
   container_of(dev, struct panthor_kmod_dev, base)

#define pan_vm_to_panthor_vm(vm) \
   container_of(vm, struct panthor_kmod_vm, base)

#define pan_bo_to_panthor_bo(bo) \
   container_of(bo, struct panthor_kmod_bo, base)

const struct pan_kmod_ops panthor_kmod_ops;

struct panthor_kmod_dev;

/* Objects used to track VAs returned through async unmaps. */
struct panthor_kmod_va_collect {
   struct list_head node;

   /* VM sync point at which the VA range should be released. */
   uint64_t sync_point;

   /* Start of the VA range to release. */
   uint64_t va;

   /* Size of the VA range to release. */
   uint64_t size;
};

struct panthor_kmod_vm {
   struct pan_kmod_vm base;

   /* Fields used for auto-VA management. Since the kernel doesn't do it for
    * us, we need to deal with the VA allocation ourselves.
    */
   struct {
      /* Lock protecting VA allocation/freeing. */
      simple_mtx_t lock;

      /* VA heap used to automatically assign a VA for non executable buffers.
       * This heap is prefered when there's space left, but we fallback to
       * the "any" heap otherwise.
       */
      struct {
         struct util_vma_heap heap;
         uint64_t start;
      } no_exec;

      /* VA heap used to automatically assign a VA for any kind of buffer. */
      struct {
         struct util_vma_heap heap;
      } any;

      /* VA ranges to garbage collect. */
      struct list_head gc_list;
   } auto_va;

   /* Fields used for VM activity tracking (TRACK_ACTIVITY flag). */
   struct {
      /* VM sync handle. */
      uint32_t handle;

      /* Current VM sync point. Incremented every time a GPU job or VM
       * operation is issued.
       */
      uint64_t point;

      /* Lock protecting insertion of sync points to the timeline syncobj. */
      simple_mtx_t lock;
   } sync;
};

struct panthor_kmod_ops {
   int (*ioctl)(const struct panthor_kmod_dev *dev,
                unsigned long cmd, void *args);
   int (*get_dmabuf_fd)(struct pan_kmod_bo *bo);
};

struct panthor_kmod_dev {
   struct pan_kmod_dev base;

   /* Userspace mapping of the LATEST_FLUSH_ID register page. */
   uint32_t *flush_id;

   /* Cached device properties. Filled at device creation time. */
   struct {
      struct drm_panthor_gpu_info gpu;
      struct drm_panthor_csif_info csif;
      struct drm_panthor_mmu_info mmu;
      struct drm_panthor_timestamp_info timestamp;
      struct drm_panthor_group_priorities_info group_priorities;
   } props;

   /* Panthor operations */
   struct panthor_kmod_ops ops;
};

struct panthor_kmod_bo {
   struct pan_kmod_bo base;
   struct {
      /* BO sync handle. Will point to the VM BO if the object is not shared. */
      uint32_t handle;

      /* BO read sync point. Zero when the object is shared. */
      uint64_t read_point;

      /* BO write sync point. Zero when the object is shared. */
      uint64_t write_point;
   } sync;
};

/* Public panthor kmod ioctl helper */
int
panthor_kmod_ioctl_notrace(const struct pan_kmod_dev *dev, unsigned long cmd,
                           void *args)
{
   struct panthor_kmod_dev *panthor_dev = pan_dev_to_panthor_dev(dev);

   return panthor_dev->ops.ioctl(panthor_dev, cmd, args);
}


/* Panthor Native ioctl kmod function */
static int
panthor_kmod_native_ioctl(const struct panthor_kmod_dev *dev,
                          unsigned long cmd, void *args)
{
    return drmIoctl(dev->base.fd, cmd, args);
}

static int
panthor_kmod_native_get_dmabuf_fd(struct pan_kmod_bo *bo)
{
   int dmabuf_fd = -1;
   drmPrimeHandleToFD(bo->dev->fd, bo->handle,
                      DRM_CLOEXEC | DRM_RDWR, &dmabuf_fd);
   return dmabuf_fd;
}

static uint32_t
to_kmod_group_allow_priority_flags(uint32_t panthor_flags)
{
   uint32_t kmod_flags = 0;

   if (panthor_flags & BITFIELD_BIT(PANTHOR_GROUP_PRIORITY_REALTIME))
      kmod_flags |= PAN_KMOD_GROUP_ALLOW_PRIORITY_REALTIME;

   if (panthor_flags & BITFIELD_BIT(PANTHOR_GROUP_PRIORITY_HIGH))
      kmod_flags |= PAN_KMOD_GROUP_ALLOW_PRIORITY_HIGH;

   if (panthor_flags & BITFIELD_BIT(PANTHOR_GROUP_PRIORITY_MEDIUM))
      kmod_flags |= PAN_KMOD_GROUP_ALLOW_PRIORITY_MEDIUM;

   if (panthor_flags & BITFIELD_BIT(PANTHOR_GROUP_PRIORITY_LOW))
      kmod_flags |= PAN_KMOD_GROUP_ALLOW_PRIORITY_LOW;

   return kmod_flags;
}

static void
panthor_dev_query_thread_props(struct panthor_kmod_dev *panthor_dev)
{
   struct pan_kmod_dev_props *props = &panthor_dev->base.props;

   props->max_threads_per_wg = panthor_dev->props.gpu.thread_max_workgroup_size;
   props->max_threads_per_core = panthor_dev->props.gpu.max_threads;
   props->max_tasks_per_core = panthor_dev->props.gpu.thread_features >> 24;
   props->num_registers_per_core =
      panthor_dev->props.gpu.thread_features & 0x3fffff;
   props->num_threads_active_granularity =
      panthor_dev->props.gpu.thread_num_active_granularity;

   /* We assume that all required thread properties are populated. If we ever
    * have a GPU that have one of the required THREAD_xxx register that's zero,
    * we can always add a quirk here.
    */
   assert(
      (props->max_threads_per_wg || props->num_threads_active_granularity) &&
      props->max_threads_per_core && props->max_tasks_per_core &&
      props->num_registers_per_core);

   /* There is no THREAD_TLS_ALLOC register on v10+, and the maximum number
    * of TLS instance per core is assumed to be the maximum number of threads
    * per core.
    */
   props->max_tls_instance_per_core = props->max_threads_per_core;
}

static void
panthor_dev_query_props(struct panthor_kmod_dev *panthor_dev)
{
   struct pan_kmod_dev_props *props = &panthor_dev->base.props;

   bool has_wide_id = panthor_dev->props.gpu.gpu_id_wide != 0;
   assert(!has_wide_id || panthor_dev->props.gpu.gpu_id == 0);

   bool has_wide_l2_features = panthor_dev->props.gpu.l2_features_wide != 0;
   assert(!has_wide_l2_features || panthor_dev->props.gpu.l2_features == 0);

   *props = (struct pan_kmod_dev_props){
      .gpu_id = has_wide_id ? panthor_dev->props.gpu.gpu_id_wide
                            : panthor_dev->props.gpu.gpu_id,
      .gpu_variant = panthor_dev->props.gpu.core_features & 0xff,
      .gpu_features = panthor_dev->props.gpu.gpu_features,
      .shader_present = panthor_dev->props.gpu.shader_present,
      .tiler_features = panthor_dev->props.gpu.tiler_features,
      .mem_features = panthor_dev->props.gpu.mem_features,
      .mmu_features = panthor_dev->props.gpu.mmu_features,
      .pgsize_bitmap = panthor_dev->props.mmu.page_size_bitmap,
      .l2_features = has_wide_l2_features
                        ? panthor_dev->props.gpu.l2_features_wide
                        : panthor_dev->props.gpu.l2_features,

      /* This register does not exist because AFBC is no longer optional. */
      .afbc_features = 0,

      /* Access to timstamp from the GPU is always supported on Panthor. */
      .gpu_can_query_timestamp = true,

      .timestamp_frequency = panthor_dev->props.timestamp.timestamp_frequency,

      .allowed_group_priorities_mask = to_kmod_group_allow_priority_flags(
         panthor_dev->props.group_priorities.allowed_mask),

      .supported_bo_flags = PAN_KMOD_BO_FLAG_EXECUTABLE |
                            PAN_KMOD_BO_FLAG_NO_MMAP |
                            PAN_KMOD_BO_FLAG_GPU_UNCACHED,
   };

   if (props->timestamp_frequency) {
      props->timestamp_cycles_to_ns_factor =
         (double)NSEC_PER_SEC / props->timestamp_frequency;
   }

   if (pan_kmod_driver_version_at_least(&panthor_dev->base.driver, 1, 6))
      props->timestamp_device_coherent = true;

   if (pan_kmod_driver_version_at_least(&panthor_dev->base.driver, 1, 7)) {
      props->is_io_coherent = panthor_dev->props.gpu.selected_coherency !=
                              DRM_PANTHOR_GPU_COHERENCY_NONE;
      props->supported_bo_flags |= PAN_KMOD_BO_FLAG_WB_MMAP;
   }

   if (pan_kmod_driver_version_at_least(&panthor_dev->base.driver, 1, 9))
      props->supported_vm_op_flags |= PAN_KMOD_VM_OP_OP_MAP_SPARSE;

   static_assert(sizeof(props->texture_features) ==
                    sizeof(panthor_dev->props.gpu.texture_features),
                 "Mismatch in texture_features array size");

   memcpy(props->texture_features, panthor_dev->props.gpu.texture_features,
          sizeof(props->texture_features));

   panthor_dev_query_thread_props(panthor_dev);
   props->supports_madvise = false;
}

static int
panthor_kmod_dev_info_query(struct panthor_kmod_dev *panthor_dev,
                            const struct pan_kmod_driver *drv_info)
{
   /* Cache GPU and CSIF information. */
   struct drm_panthor_dev_query query = {
      .type = DRM_PANTHOR_DEV_QUERY_GPU_INFO,
      .size = sizeof(panthor_dev->props.gpu),
      .pointer = (uint64_t)(uintptr_t)&panthor_dev->props.gpu,
   };

   int ret = panthor_kmod_ioctl(&panthor_dev->base,
                                DRM_IOCTL_PANTHOR_DEV_QUERY, &query);
   if (ret) {
      mesa_loge("DRM_IOCTL_PANTHOR_DEV_QUERY failed (err=%d)", errno);
      return -1;
   }

   query = (struct drm_panthor_dev_query){
      .type = DRM_PANTHOR_DEV_QUERY_CSIF_INFO,
      .size = sizeof(panthor_dev->props.csif),
      .pointer = (uint64_t)(uintptr_t)&panthor_dev->props.csif,
   };

   ret = panthor_kmod_ioctl(&panthor_dev->base,
                            DRM_IOCTL_PANTHOR_DEV_QUERY, &query);
   if (ret) {
      mesa_loge("DRM_IOCTL_PANTHOR_DEV_QUERY failed (err=%d)", errno);
      return -1;
   }

   if (pan_kmod_driver_version_at_least(drv_info, 1, 9)) {
      query = (struct drm_panthor_dev_query){
         .type = DRM_PANTHOR_DEV_QUERY_MMU_INFO,
         .size = sizeof(panthor_dev->props.mmu),
         .pointer = (uint64_t)(uintptr_t)&panthor_dev->props.mmu,
      };

      ret = panthor_kmod_ioctl(&panthor_dev->base,
                               DRM_IOCTL_PANTHOR_DEV_QUERY, &query);
      if (ret) {
         mesa_loge("DRM_IOCTL_PANTHOR_DEV_QUERY failed (err=%d)", errno);
         return -1;
      }
   } else {
      panthor_dev->props.mmu.page_size_bitmap = PAN_PGSIZE_4K | PAN_PGSIZE_2M;
   }

   if (pan_kmod_driver_version_at_least(drv_info, 1, 1)) {
      query = (struct drm_panthor_dev_query){
         .type = DRM_PANTHOR_DEV_QUERY_TIMESTAMP_INFO,
         .size = sizeof(panthor_dev->props.timestamp),
         .pointer = (uint64_t)(uintptr_t)&panthor_dev->props.timestamp,
      };

      ret = panthor_kmod_ioctl(&panthor_dev->base,
                               DRM_IOCTL_PANTHOR_DEV_QUERY, &query);
      if (ret) {
         mesa_loge("DRM_IOCTL_PANTHOR_DEV_QUERY failed (err=%d)", errno);
         return -1;
      }
   }

   if (pan_kmod_driver_version_at_least(drv_info, 1, 2)) {
      query = (struct drm_panthor_dev_query){
         .type = DRM_PANTHOR_DEV_QUERY_GROUP_PRIORITIES_INFO,
         .size = sizeof(panthor_dev->props.group_priorities),
         .pointer = (uint64_t)(uintptr_t)&panthor_dev->props.group_priorities,
      };

      ret = panthor_kmod_ioctl(&panthor_dev->base,
                               DRM_IOCTL_PANTHOR_DEV_QUERY, &query);
      if (ret) {
         mesa_loge("DRM_IOCTL_PANTHOR_DEV_QUERY failed (err=%d)", errno);
         return -1;
      }
   } else {
      /* If the query isn't available, Panthor always allow LOW and MEDIUM
       * priority */
      panthor_dev->props.group_priorities.allowed_mask |=
         BITFIELD_BIT(PANTHOR_GROUP_PRIORITY_MEDIUM);
      panthor_dev->props.group_priorities.allowed_mask |=
         BITFIELD_BIT(PANTHOR_GROUP_PRIORITY_LOW);
   }

   return 0;
}

static int
panthor_kmod_dev_set_user_mmio_offset(struct panthor_kmod_dev *panthor_dev,
                                      const struct pan_kmod_driver *drv_info)
{
   /* Map the LATEST_FLUSH_ID register at device creation time. */
   if (pan_kmod_driver_version_at_least(drv_info, 1, 5)) {
      struct drm_panthor_set_user_mmio_offset user_mmio_offset = {
         .offset = DRM_PANTHOR_USER_MMIO_OFFSET,
      };

      int ret = panthor_kmod_ioctl(&panthor_dev->base,
                                   DRM_IOCTL_PANTHOR_SET_USER_MMIO_OFFSET,
                                   &user_mmio_offset);
      if (ret) {
         mesa_loge("DRM_IOCTL_PANTHOR_SET_USER_MMIO_OFFSET, failed (err=%d)", errno);
         return -1;
      }
   }

   return 0;
}

static struct pan_kmod_dev *
panthor_kmod_dev_create(int fd, uint32_t flags,
                        const struct pan_kmod_allocator *allocator)
{
   struct pan_kmod_driver drv_info;

   if (!pan_kmod_drm_drv_match(fd, "panthor", &drv_info))
      return NULL;

   struct panthor_kmod_dev *panthor_dev =
      pan_kmod_alloc(allocator, sizeof(*panthor_dev));
   if (!panthor_dev) {
      mesa_loge("failed to allocate a panthor_kmod_dev object");
      return NULL;
   }

   // Idealy FD should be set only by pan_kmod_dev_init, but we need it now.
   panthor_dev->base.fd = fd;
   panthor_dev->ops = (struct panthor_kmod_ops) {
      .ioctl = panthor_kmod_native_ioctl,
      .get_dmabuf_fd = panthor_kmod_native_get_dmabuf_fd,
   };

   if (panthor_kmod_dev_info_query(panthor_dev, &drv_info))
      goto err_free_dev;

   if (panthor_kmod_dev_set_user_mmio_offset(panthor_dev, &drv_info))
      goto err_free_dev;

   panthor_dev->flush_id = os_mmap(0, getpagesize(), PROT_READ, MAP_SHARED, fd,
                                   DRM_PANTHOR_USER_FLUSH_ID_MMIO_OFFSET);
   if (panthor_dev->flush_id == MAP_FAILED) {
      mesa_loge("failed to mmap the LATEST_FLUSH_ID register (err=%d)", errno);
      goto err_free_dev;
   }

   int ret = pan_kmod_dev_init(&panthor_dev->base, fd, flags, &drv_info, allocator,
                               &panthor_kmod_ops, util_sync_provider_drm(fd));
   if (ret)
      goto err_free_dev;

   panthor_dev_query_props(panthor_dev);

   return &panthor_dev->base;

err_free_dev:
   pan_kmod_free(allocator, panthor_dev);
   return NULL;
}

static void
panthor_kmod_dev_destroy(struct pan_kmod_dev *dev)
{
   struct panthor_kmod_dev *panthor_dev = pan_dev_to_panthor_dev(dev);

   os_munmap(panthor_dev->flush_id, getpagesize());
   pan_kmod_dev_cleanup(dev);
   pan_kmod_free(dev->allocator, panthor_dev);
}

static struct pan_kmod_va_range
panthor_kmod_dev_query_user_va_range(const struct pan_kmod_dev *dev)
{
   struct panthor_kmod_dev *panthor_dev = pan_dev_to_panthor_dev(dev);
   uint8_t va_bits = MMU_FEATURES_VA_BITS(panthor_dev->props.gpu.mmu_features);

   /* If we have less than 32-bit VA space it starts to be tricky, so let's
    * assume we always have at least that.
    */
   assert(va_bits >= 32);

   return (struct pan_kmod_va_range){
      .start = 0,

      /* 3G/1G user/kernel VA split for 32-bit VA space. Otherwise, we reserve
       * half of the VA space for kernel objects.
       */
      .size =
         va_bits == 32 ? (1ull << (va_bits - 2)) * 3 : 1ull << (va_bits - 1),
   };
}

static uint32_t
to_panthor_bo_flags(uint32_t flags)
{
   uint32_t panthor_flags = 0;

   if (flags & PAN_KMOD_BO_FLAG_NO_MMAP)
      panthor_flags |= DRM_PANTHOR_BO_NO_MMAP;

   if (flags & PAN_KMOD_BO_FLAG_WB_MMAP) {
      assert(!(flags & PAN_KMOD_BO_FLAG_NO_MMAP));
      panthor_flags |= DRM_PANTHOR_BO_WB_MMAP;
   }

   return panthor_flags;
}

static struct pan_kmod_bo *
panthor_kmod_bo_alloc(struct pan_kmod_dev *dev,
                      struct pan_kmod_vm *exclusive_vm, uint64_t size,
                      uint32_t flags)
{
   /* We don't support allocating on-fault. */
   if (flags & PAN_KMOD_BO_FLAG_ALLOC_ON_FAULT) {
      mesa_loge("panthor_kmod doesn't support PAN_KMOD_BO_FLAG_ALLOC_ON_FAULT");
      return NULL;
   }

   struct panthor_kmod_vm *panthor_vm =
      exclusive_vm ? pan_vm_to_panthor_vm(exclusive_vm) : NULL;
   struct panthor_kmod_bo *bo = pan_kmod_dev_alloc(dev, sizeof(*bo));
   if (!bo) {
      mesa_loge("failed to allocate a panthor_kmod_bo object");
      return NULL;
   }

   struct drm_panthor_bo_create req = {
      .size = size,
      .flags = to_panthor_bo_flags(flags),
      .exclusive_vm_id = panthor_vm ? panthor_vm->base.handle : 0,
   };

   int ret = panthor_kmod_ioctl(dev, DRM_IOCTL_PANTHOR_BO_CREATE, &req);
   if (ret) {
      mesa_loge("DRM_IOCTL_PANTHOR_BO_CREATE failed (err=%d)", errno);
      goto err_free_bo;
   }

   if (!exclusive_vm) {
      /* For buffers we know will be shared, create our own syncobj. */
      int ret = drmSyncobjCreate(dev->fd, DRM_SYNCOBJ_CREATE_SIGNALED,
                                 &bo->sync.handle);
      if (ret) {
         mesa_loge("drmSyncobjCreate() failed (err=%d)", errno);
         goto err_destroy_bo;
      }
   } else {
      /* If the buffer is private to the VM, we just use the VM syncobj. */
      bo->sync.handle = panthor_vm->sync.handle;
   }

   bo->sync.read_point = bo->sync.write_point = 0;

   pan_kmod_bo_init(&bo->base, dev, exclusive_vm, req.size, flags, req.handle);
   return &bo->base;

err_destroy_bo:
   drmCloseBufferHandle(dev->fd, req.handle);
err_free_bo:
   pan_kmod_dev_free(dev, bo);
   return NULL;
}

static void
panthor_kmod_bo_free(struct pan_kmod_bo *bo)
{
   struct panthor_kmod_bo *panthor_bo = pan_bo_to_panthor_bo(bo);

   pan_kmod_bo_cleanup(bo);

   if (!bo->exclusive_vm)
      drmSyncobjDestroy(bo->dev->fd, panthor_bo->sync.handle);

   drmCloseBufferHandle(bo->dev->fd, bo->handle);
   pan_kmod_dev_free(bo->dev, bo);
}

static int
panthor_kmod_init_imported_bo(struct pan_kmod_dev *dev,
                              struct panthor_kmod_bo *panthor_bo,
                              uint32_t handle, uint64_t size)
{
   uint32_t flags = PAN_KMOD_BO_FLAG_IMPORTED;
   int ret;
   if (pan_kmod_driver_version_at_least(&dev->driver, 1, 7)) {
      struct drm_panthor_bo_query_info args = {
         .handle = handle,
      };

      int ret = panthor_kmod_ioctl(dev, DRM_IOCTL_PANTHOR_BO_QUERY_INFO, &args);
      if (ret) {
         mesa_loge("PANTHOR_BO_QUERY_INFO failed (err=%d)", errno);
         return ret;
      }

      /* FIXME: If the BO comes from a different subsystem
       * (args.extra_flags & DRM_PANTHOR_BO_IS_IMPORTED), we should normally
       * add extra DMA_BUF_IOCTL_SYNC calls around CPU accesses to ensure the
       * CPU mapping consistency, but this is something we never worried about
       * (we've always assumed exporters were exposing uncached mappings with
       * NOP {begin,end}_cpu_access() implementations), and it worked fine until
       * now.
       * The long term plan is to hook up DMA_BUF_IOCTL_SYNC, but this requires
       * more work.
       */
   }

   /* Create a unsignalled syncobj on import. Will serve as a
    * temporary container for the exported dmabuf sync file.
    */
   ret = pan_kmod_sync_create(dev, 0, &panthor_bo->sync.handle);
   if (ret) {
      mesa_loge("drmSyncobjCreate() failed (err=%d)", errno);
      return ret;
   }

   pan_kmod_bo_init(&panthor_bo->base, dev, NULL, size, flags, handle);

   return 0;
}

static struct pan_kmod_bo *
panthor_kmod_bo_import_handle(struct pan_kmod_dev *dev, uint32_t handle,
                              uint64_t size)
{
   struct panthor_kmod_bo *panthor_bo =
      pan_kmod_dev_alloc(dev, sizeof(*panthor_bo));
   if (!panthor_bo) {
      mesa_loge("failed to allocate a panthor_kmod_bo object");
      return NULL;
   }

   if (panthor_kmod_init_imported_bo(dev, panthor_bo, handle, size))
      goto err_free_bo;

   return &panthor_bo->base;

err_free_bo:
   pan_kmod_dev_free(dev, panthor_bo);
   return NULL;
}

static struct pan_kmod_bo *
panthor_kmod_bo_import(struct pan_kmod_dev *dev, int fd)
{
   struct pan_kmod_bo *bo = NULL;
   struct pan_kmod_bo **slot;
   uint32_t handle;

   if (drmPrimeFDToHandle(dev->fd, fd, &handle))
      return NULL;

   slot = util_sparse_array_get(&dev->handle_to_bo.array, handle);
   if (!slot)
      goto err_close_handle;

   if (*slot) {
      bo = *slot;

      p_atomic_inc(&bo->refcnt);
   } else {
      size_t bo_size = lseek(fd, 0, SEEK_END);
      if (bo_size == 0 || bo_size == (size_t)-1) {
         mesa_loge("invalid dmabuf size");
         goto err_close_handle;
      }

      bo = panthor_kmod_bo_import_handle(dev, handle, bo_size);
      if (!bo)
         goto err_close_handle;

      *slot = bo;
   }

   return bo;

err_close_handle:
   drmCloseBufferHandle(dev->fd, handle);
   return NULL;
}

static inline int
panthor_kmod_bo_post_export(struct pan_kmod_bo *bo, int dmabuf_fd)
{
   struct panthor_kmod_bo *panthor_bo = pan_bo_to_panthor_bo(bo);

   bool shared =
      bo->flags & (PAN_KMOD_BO_FLAG_EXPORTED | PAN_KMOD_BO_FLAG_IMPORTED);

   /* If the BO wasn't already shared, we migrate our internal sync points to
    * the dmabuf itself, so implicit sync can work correctly after this point.
    */
   if (!shared) {
      if (panthor_bo->sync.read_point || panthor_bo->sync.write_point) {
         struct dma_buf_import_sync_file isync = {
            .flags = DMA_BUF_SYNC_RW,
         };
         int ret = pan_kmod_sync_export_file(bo->dev, panthor_bo->sync.handle,
                                             &isync.fd);
         if (ret) {
            mesa_loge("drmSyncobjExportSyncFile() failed (err=%d)", errno);
            return -1;
         }

         ret = pan_kmod_ioctl(dmabuf_fd, DMA_BUF_IOCTL_IMPORT_SYNC_FILE,
                              &isync);
         close(isync.fd);
         if (ret) {
            mesa_loge("DMA_BUF_IOCTL_IMPORT_SYNC_FILE failed (err=%d)", errno);
            return -1;
         }
      }

      /* Make sure we reset the syncobj on export. We will use it as a
       * temporary binary syncobj to import sync_file FD from now on.
       */
      int ret = pan_kmod_sync_reset(bo->dev, &panthor_bo->sync.handle, 1);
      if (ret) {
         mesa_loge("drmSyncobjReset() failed (err=%d)", errno);
         return -1;
      }

      panthor_bo->sync.read_point = 0;
      panthor_bo->sync.write_point = 0;
   }

   bo->flags |= PAN_KMOD_BO_FLAG_EXPORTED;
   return 0;
}

static inline int
panthor_kmod_bo_export(struct pan_kmod_bo *bo)
{
   int fd;

   if (drmPrimeHandleToFD(bo->dev->fd, bo->handle, DRM_CLOEXEC | DRM_RDWR,
                          &fd)) {
      mesa_loge("drmPrimeHandleToFD() failed (err=%d)", errno);
      return -1;
   }

   if (panthor_kmod_bo_post_export(bo, fd)) {
      close(fd);
      return -1;
   }

   return fd;
}

static off_t
panthor_kmod_bo_get_mmap_offset(struct pan_kmod_bo *bo)
{
   struct drm_panthor_bo_mmap_offset req = {.handle = bo->handle};
   int ret = panthor_kmod_ioctl(bo->dev, DRM_IOCTL_PANTHOR_BO_MMAP_OFFSET,
                                &req);

   if (ret) {
      mesa_loge("DRM_IOCTL_PANTHOR_BO_MMAP_OFFSET failed (err=%d)", errno);
      return -1;
   }

   return req.offset;
}

static inline void *
panthor_kmod_bo_mmap(struct pan_kmod_bo *bo, int prot, int flags,
                     void *host_addr)
{
   off_t mmap_offset;

   mmap_offset = panthor_kmod_bo_get_mmap_offset(bo);
   if (mmap_offset < 0)
      return MAP_FAILED;

   return os_mmap(host_addr, bo->size, prot, flags, bo->dev->fd, mmap_offset);
}

static bool
panthor_kmod_bo_wait(struct pan_kmod_bo *bo, int64_t timeout_ns,
                     bool for_read_only_access)
{
   struct panthor_kmod_dev *panthor_dev = pan_dev_to_panthor_dev(bo->dev);
   struct panthor_kmod_bo *panthor_bo = pan_bo_to_panthor_bo(bo);
   bool shared =
      bo->flags & (PAN_KMOD_BO_FLAG_EXPORTED | PAN_KMOD_BO_FLAG_IMPORTED);

   if (shared) {
      /* If the object is shared, we have to do this export sync-file dance
       * to reconcile with the implicit sync model. This implies exporting
       * our GEM object as a dma-buf and closing it right after the
       * EXPORT_SYNC_FILE, unfortunately.
       */
      int ret;
      int dmabuf_fd = panthor_dev->ops.get_dmabuf_fd(bo);
      if (dmabuf_fd < 0) {
         mesa_loge("drmPrimeHandleToFD() failed (err=%d)", errno);
         return false;
      }

      struct dma_buf_export_sync_file esync = {
         .flags = for_read_only_access ? DMA_BUF_SYNC_READ : DMA_BUF_SYNC_RW,
      };

      ret = pan_kmod_ioctl(dmabuf_fd, DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &esync);
      close(dmabuf_fd);

      if (ret) {
         mesa_loge("DMA_BUF_IOCTL_EXPORT_SYNC_FILE failed (err=%d)", errno);
         return false;
      }

      ret = sync_wait(esync.fd, timeout_ns / 1000000);
      close(esync.fd);
      return ret == 0;
   } else {
      /* Waiting on non-shared object is much simpler. We just pick the
       * right sync point based on for_read_only_access and call
       * drmSyncobjTimelineWait().
       */
      uint64_t sync_point =
         for_read_only_access
            ? panthor_bo->sync.write_point
            : MAX2(panthor_bo->sync.write_point, panthor_bo->sync.read_point);

      if (!sync_point)
         return true;

      int64_t abs_timeout_ns = timeout_ns < INT64_MAX - os_time_get_nano()
                                  ? timeout_ns + os_time_get_nano()
                                  : INT64_MAX;
      int ret = pan_kmod_sync_timeline_wait(bo->dev, &panthor_bo->sync.handle,
                                            &sync_point, 1, abs_timeout_ns,
                                            DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL,
                                            NULL);
      if (ret >= 0)
         return true;

      if (ret != -ETIME)
         mesa_loge("DMA_BUF_IOCTL_EXPORT_SYNC_FILE failed (err=%d)", ret);

      return false;
   }
}

static int
panthor_kmod_flush_bo_map_syncs(struct pan_kmod_dev *dev)
{
   STACK_ARRAY(struct drm_panthor_bo_sync_op, panthor_ops,
               util_dynarray_num_elements(&dev->pending_bo_syncs.array,
                                          struct pan_kmod_deferred_bo_sync));

   uint32_t panthor_count = 0;
   util_dynarray_foreach(&dev->pending_bo_syncs.array,
                         struct pan_kmod_deferred_bo_sync, sync) {
      panthor_ops[panthor_count++] = (struct drm_panthor_bo_sync_op){
         .handle = sync->bo->handle,
         .type = sync->type == PAN_KMOD_BO_SYNC_CPU_CACHE_FLUSH
                    ? DRM_PANTHOR_BO_SYNC_CPU_CACHE_FLUSH
                    : DRM_PANTHOR_BO_SYNC_CPU_CACHE_FLUSH_AND_INVALIDATE,
         .offset = sync->start,
         .size = sync->size,
      };
   }

   struct drm_panthor_bo_sync req = {
      .ops = DRM_PANTHOR_OBJ_ARRAY(panthor_count, panthor_ops),
   };
   int ret = panthor_kmod_ioctl(dev, DRM_IOCTL_PANTHOR_BO_SYNC, &req);
   if (ret)
      mesa_loge("DRM_IOCTL_PANTHOR_BO_SYNC failed (err=%d)", errno);

   STACK_ARRAY_FINISH(panthor_ops);

   return ret;
}

/* Attach a sync to a buffer object. */
int
panthor_kmod_bo_attach_sync_point(struct pan_kmod_bo *bo, uint32_t sync_handle,
                                  uint64_t sync_point, bool written)
{
   struct panthor_kmod_dev *panthor_dev = pan_dev_to_panthor_dev(bo->dev);
   struct panthor_kmod_bo *panthor_bo = pan_bo_to_panthor_bo(bo);
   struct panthor_kmod_vm *panthor_vm =
      bo->exclusive_vm ? pan_vm_to_panthor_vm(bo->exclusive_vm) : NULL;
   bool shared =
      bo->flags & (PAN_KMOD_BO_FLAG_EXPORTED | PAN_KMOD_BO_FLAG_IMPORTED);

   if (shared) {
      /* Reconciling explicit/implicit sync again: we need to import the
       * new sync point in the dma-buf, so other parties can rely on
       * implicit deps.
       */
      struct dma_buf_import_sync_file isync = {
         .flags = written ? DMA_BUF_SYNC_RW : DMA_BUF_SYNC_READ,
      };
      int dmabuf_fd;
      int ret = pan_kmod_sync_export_file(bo->dev, sync_handle, &isync.fd);
      if (ret) {
         mesa_loge("drmSyncobjExportSyncFile() failed (err=%d)", errno);
         return -1;
      }

      dmabuf_fd = panthor_dev->ops.get_dmabuf_fd(bo);
      if (dmabuf_fd < 0) {
         mesa_loge("drmPrimeHandleToFD() failed (err=%d)", errno);
         close(isync.fd);
         return -1;
      }

      ret = pan_kmod_ioctl(dmabuf_fd, DMA_BUF_IOCTL_IMPORT_SYNC_FILE, &isync);
      close(dmabuf_fd);
      close(isync.fd);
      if (ret) {
         mesa_loge("DMA_BUF_IOCTL_IMPORT_SYNC_FILE failed (err=%d)", errno);
         return -1;
      }
   } else if (panthor_vm) {
      /* Private BOs should be passed the VM syncobj. */
      assert(sync_handle == panthor_vm->sync.handle);

      panthor_bo->sync.read_point =
         MAX2(sync_point, panthor_bo->sync.read_point);
      if (written) {
         panthor_bo->sync.write_point =
            MAX2(sync_point, panthor_bo->sync.write_point);
      }
   } else {
      /* For non-private BOs that are not shared yet, we add a new sync point
       * to our timeline syncobj, and push the sync there.
       */
      uint32_t new_sync_point =
         MAX2(panthor_bo->sync.write_point, panthor_bo->sync.read_point) + 1;

      int ret = pan_kmod_sync_transfer(bo->dev, panthor_bo->sync.handle,
                                       new_sync_point, sync_handle, sync_point, 0);
      if (ret) {
         mesa_loge("drmSyncobjTransfer() failed (err=%d)", errno);
         return -1;
      }

      panthor_bo->sync.read_point = new_sync_point;
      if (written)
         panthor_bo->sync.write_point = new_sync_point;
   }

   return 0;
}

/* Get the sync point for a read or write operation on a buffer object. */
int
panthor_kmod_bo_get_sync_point(struct pan_kmod_bo *bo, uint32_t *sync_handle,
                               uint64_t *sync_point, bool for_read_only_access)
{
   struct panthor_kmod_dev *panthor_dev = pan_dev_to_panthor_dev(bo->dev);
   struct panthor_kmod_bo *panthor_bo = pan_bo_to_panthor_bo(bo);
   bool shared =
      bo->flags & (PAN_KMOD_BO_FLAG_EXPORTED | PAN_KMOD_BO_FLAG_IMPORTED);

   if (shared) {
      /* Explicit/implicit sync reconciliation point. We need to export
       * a sync-file from the dmabuf and make it a syncobj.
       */
      int ret;
      int dmabuf_fd = panthor_dev->ops.get_dmabuf_fd(bo);
      if (dmabuf_fd < 0) {
         mesa_loge("drmPrimeHandleToFD() failed (err=%d)\n", errno);
         return -1;
      }

      struct dma_buf_export_sync_file esync = {
         .flags = for_read_only_access ? DMA_BUF_SYNC_READ : DMA_BUF_SYNC_RW,
      };

      ret = pan_kmod_ioctl(dmabuf_fd, DMA_BUF_IOCTL_EXPORT_SYNC_FILE, &esync);
      close(dmabuf_fd);
      if (ret) {
         mesa_loge("DMA_BUF_IOCTL_EXPORT_SYNC_FILE failed (err=%d)", errno);
         return -1;
      }

      /* We store the resulting sync in our BO syncobj, which will be assigned
       * a new sync next time we enter this function.
       */
      ret = pan_kmod_sync_import_file(bo->dev, panthor_bo->sync.handle,
                                      esync.fd);
      close(esync.fd);
      if (ret) {
         mesa_loge("drmSyncobjImportSyncFile() failed (err=%d)", errno);
         return -1;
      }

      /* The syncobj is a binary syncobj in that case. */
      *sync_handle = panthor_bo->sync.handle;
      *sync_point = 0;
   } else {
      /* Fortunately, the non-shared path is much simpler, we just return
       * the read/write sync point depending on the access type. The syncobj
       * is a timeline syncobj in that case.
       */
      *sync_handle = panthor_bo->sync.handle;
      *sync_point = for_read_only_access ? panthor_bo->sync.write_point
                                         : MAX2(panthor_bo->sync.read_point,
                                                panthor_bo->sync.write_point);
   }
   return 0;
}

static struct pan_kmod_vm *
panthor_kmod_vm_create(struct pan_kmod_dev *dev, uint32_t flags,
                       uint64_t user_va_start, uint64_t user_va_range)
{
   struct panthor_kmod_vm *panthor_vm =
      pan_kmod_dev_alloc(dev, sizeof(*panthor_vm));
   if (!panthor_vm) {
      mesa_loge("failed to allocate a panthor_kmod_vm object");
      return NULL;
   }

   if (flags & PAN_KMOD_VM_FLAG_AUTO_VA) {
      uint64_t user_va_end = user_va_start + user_va_range;
      uint64_t any_heap_va_end = MIN2(user_va_end,
                                      ALIGN_POT(user_va_start + 1, 1ull << 32));

      simple_mtx_init(&panthor_vm->auto_va.lock, mtx_plain);
      list_inithead(&panthor_vm->auto_va.gc_list);

      util_vma_heap_init(&panthor_vm->auto_va.any.heap, user_va_start,
                         any_heap_va_end - user_va_start);
      panthor_vm->auto_va.no_exec.start = any_heap_va_end;
      util_vma_heap_init(&panthor_vm->auto_va.no_exec.heap, any_heap_va_end,
                         user_va_end - any_heap_va_end);
   }

   if (flags & PAN_KMOD_VM_FLAG_TRACK_ACTIVITY) {
      simple_mtx_init(&panthor_vm->sync.lock, mtx_plain);
      panthor_vm->sync.point = 0;
      if (pan_kmod_sync_create(dev, DRM_SYNCOBJ_CREATE_SIGNALED,
                               &panthor_vm->sync.handle)) {
         mesa_loge("pan_kmod_sync_create() failed (err=%d)", errno);
         goto err_free_vm;
      }
   }

   struct drm_panthor_vm_create req = {
      .user_va_range = user_va_start + user_va_range,
   };

   if (panthor_kmod_ioctl(dev, DRM_IOCTL_PANTHOR_VM_CREATE, &req)) {
      mesa_loge("DRM_IOCTL_PANTHOR_VM_CREATE failed (err=%d)", errno);
      goto err_destroy_sync;
   }

   pan_kmod_vm_init(&panthor_vm->base, dev, req.id, flags);
   return &panthor_vm->base;

err_destroy_sync:
   if (flags & PAN_KMOD_VM_FLAG_TRACK_ACTIVITY) {
      pan_kmod_sync_destroy(dev, panthor_vm->sync.handle);
      simple_mtx_destroy(&panthor_vm->sync.lock);
   }

err_free_vm:
   if (flags & PAN_KMOD_VM_FLAG_AUTO_VA) {
      util_vma_heap_finish(&panthor_vm->auto_va.any.heap);
      util_vma_heap_finish(&panthor_vm->auto_va.no_exec.heap);
      simple_mtx_destroy(&panthor_vm->auto_va.lock);
   }

   pan_kmod_dev_free(dev, panthor_vm);
   return NULL;
}

static struct util_vma_heap *
select_heap_for_va(struct panthor_kmod_vm *vm, uint64_t va)
{
   if (va >= vm->auto_va.no_exec.start)
      return &vm->auto_va.no_exec.heap;

   return &vm->auto_va.any.heap;
}

static void
panthor_kmod_vm_collect_freed_vas(struct panthor_kmod_vm *vm)
{
   if (!(vm->base.flags & PAN_KMOD_VM_FLAG_AUTO_VA))
      return;

   bool done = false;

   simple_mtx_assert_locked(&vm->auto_va.lock);
   list_for_each_entry_safe_rev(struct panthor_kmod_va_collect, req,
                                &vm->auto_va.gc_list, node)
   {
      /* Unmaps are queued in order of execution */
      if (!done) {
         int ret = pan_kmod_sync_timeline_wait(
            vm->base.dev, &vm->sync.handle, &req->sync_point, 1, 0,
            DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, NULL);
         if (ret >= 0)
            done = true;
         else
            continue;
      }

      list_del(&req->node);
      util_vma_heap_free(select_heap_for_va(vm, req->va), req->va, req->size);
      pan_kmod_dev_free(vm->base.dev, req);
   }
}

static void
panthor_kmod_vm_destroy(struct pan_kmod_vm *vm)
{
   struct panthor_kmod_vm *panthor_vm = pan_vm_to_panthor_vm(vm);
   struct drm_panthor_vm_destroy req = {.id = vm->handle};
   int ret = panthor_kmod_ioctl(vm->dev, DRM_IOCTL_PANTHOR_VM_DESTROY, &req);
   if (ret)
      mesa_loge("DRM_IOCTL_PANTHOR_VM_DESTROY failed (err=%d)", errno);

   assert(!ret);

   if (panthor_vm->base.flags & PAN_KMOD_VM_FLAG_TRACK_ACTIVITY) {
      pan_kmod_sync_destroy(vm->dev, panthor_vm->sync.handle);
      simple_mtx_destroy(&panthor_vm->sync.lock);
   }

   if (panthor_vm->base.flags & PAN_KMOD_VM_FLAG_AUTO_VA) {
      simple_mtx_lock(&panthor_vm->auto_va.lock);
      list_for_each_entry_safe(struct panthor_kmod_va_collect, req,
                               &panthor_vm->auto_va.gc_list, node) {
         list_del(&req->node);
         util_vma_heap_free(select_heap_for_va(panthor_vm, req->va), req->va,
                            req->size);
         pan_kmod_dev_free(vm->dev, req);
      }
      util_vma_heap_finish(&panthor_vm->auto_va.any.heap);
      util_vma_heap_finish(&panthor_vm->auto_va.no_exec.heap);
      simple_mtx_unlock(&panthor_vm->auto_va.lock);
      simple_mtx_destroy(&panthor_vm->auto_va.lock);
   }

   pan_kmod_vm_cleanup(vm);
   pan_kmod_dev_free(vm->dev, panthor_vm);
}

static uint64_t
panthor_kmod_vm_alloc_va(struct panthor_kmod_vm *panthor_vm,
                         const struct pan_kmod_bo *bo, uint64_t size)
{
   uint64_t va = 0;

   assert(panthor_vm->base.flags & PAN_KMOD_VM_FLAG_AUTO_VA);

   simple_mtx_lock(&panthor_vm->auto_va.lock);
   panthor_kmod_vm_collect_freed_vas(panthor_vm);

   if (!(bo->flags & PAN_KMOD_BO_FLAG_EXECUTABLE)) {
      va = util_vma_heap_alloc(
         &panthor_vm->auto_va.no_exec.heap, size,
         pan_choose_gpu_va_alignment(&panthor_vm->base, size));
   }

   if (!va) {
      va = util_vma_heap_alloc(
         &panthor_vm->auto_va.any.heap, size,
         pan_choose_gpu_va_alignment(&panthor_vm->base, size));
   }
   simple_mtx_unlock(&panthor_vm->auto_va.lock);

   return va;
}

static void
panthor_kmod_vm_free_va(struct panthor_kmod_vm *panthor_vm, uint64_t va,
                        uint64_t size)
{
   assert(panthor_vm->base.flags & PAN_KMOD_VM_FLAG_AUTO_VA);

   simple_mtx_lock(&panthor_vm->auto_va.lock);
   util_vma_heap_free(select_heap_for_va(panthor_vm, va), va, size);
   simple_mtx_unlock(&panthor_vm->auto_va.lock);
}

static int
panthor_kmod_vm_bind(struct pan_kmod_vm *vm, enum pan_kmod_vm_op_mode mode,
                     struct pan_kmod_vm_op *ops, uint32_t op_count)
{
   struct panthor_kmod_vm *panthor_vm = pan_vm_to_panthor_vm(vm);
   struct drm_panthor_vm_bind_op bind_ops_storage[16];
   struct drm_panthor_vm_bind_op *bind_ops = NULL;
   struct drm_panthor_sync_op sync_ops_storage[16];
   struct drm_panthor_sync_op *sync_ops = NULL;
   uint32_t syncop_cnt = 0, syncop_ptr = 0;
   bool async = mode == PAN_KMOD_VM_OP_MODE_ASYNC ||
                mode == PAN_KMOD_VM_OP_MODE_DEFER_TO_NEXT_IDLE_POINT;
   bool auto_va = vm->flags & PAN_KMOD_VM_FLAG_AUTO_VA;
   bool track_activity = vm->flags & PAN_KMOD_VM_FLAG_TRACK_ACTIVITY;
   struct panthor_kmod_va_collect *cur_va_collect = NULL;
   struct list_head va_collect_list;
   uint32_t va_collect_cnt = 0;
   int ret = -1;

   /* For any asynchronous VM bind, we assume the user is managing the VM
    * address space, so we don't have to collect VMAs in that case.
    */
   if (mode == PAN_KMOD_VM_OP_MODE_ASYNC && auto_va) {
      mesa_loge(
         "auto-VA allocation is incompatible with PAN_KMOD_VM_OP_MODE_ASYNC");
      return -1;
   }

   if (mode == PAN_KMOD_VM_OP_MODE_DEFER_TO_NEXT_IDLE_POINT &&
       !track_activity) {
      mesa_loge(
         "PAN_KMOD_VM_OP_MODE_DEFER_TO_NEXT_IDLE_POINT requires PAN_KMOD_VM_FLAG_TRACK_ACTIVITY");
      return -1;
   }

   if (op_count == 0)
      return 0;

   /* If this is an async operation and VM activity tracking is enabled, we
    * reserve one syncop per VM operation for the signaling of our VM timeline
    * slot.
    */
   if (async && track_activity)
      syncop_cnt += op_count;

   /* With PAN_KMOD_VM_OP_MODE_DEFER_TO_NEXT_IDLE_POINT, we need to push our
    * wait VM syncobj in all of the submissions, hence the extra syncop per
    * operation.
    */
   if (mode == PAN_KMOD_VM_OP_MODE_DEFER_TO_NEXT_IDLE_POINT)
      syncop_cnt += op_count;

   for (uint32_t i = 0; i < op_count; i++) {
      if (pan_kmod_vm_op_check(vm, mode, &ops[i]))
         return -1;

      /* If auto-VA is used, for any asynchronous unmap operation, we need
       * to register a VA collection node and add it to the GC list.
       */
      if (auto_va && async && ops[i].type == PAN_KMOD_VM_OP_TYPE_UNMAP &&
          ops[i].va.size)
         va_collect_cnt++;

      syncop_cnt += ops[i].signal.count + ops[i].wait.count;
   }

   /* Pre-allocate the VA collection nodes. */
   list_inithead(&va_collect_list);
   for (uint32_t i = 0; i < va_collect_cnt; i++) {
      struct panthor_kmod_va_collect *va_collect =
         pan_kmod_dev_alloc(vm->dev, sizeof(*va_collect));
      if (!va_collect) {
         mesa_loge("panthor_kmod_va_collect allocation failed");
         goto out_free_va_collect;
      }

      if (!i)
         cur_va_collect = va_collect;

      list_addtail(&va_collect->node, &va_collect_list);
   }

   if (syncop_cnt && syncop_cnt > ARRAY_SIZE(sync_ops_storage)) {
      sync_ops =
         pan_kmod_dev_alloc_transient(vm->dev, sizeof(*sync_ops) * syncop_cnt);
      if (!sync_ops) {
         mesa_loge("drm_panthor_sync_op[%d] array allocation failed",
                   syncop_cnt);
         goto out_free_va_collect;
      }
   } else if (syncop_cnt) {
      sync_ops = sync_ops_storage;
      memset(sync_ops, 0, sizeof(*sync_ops) * syncop_cnt);
   }

   if (op_count > ARRAY_SIZE(bind_ops_storage)) {
      bind_ops =
         pan_kmod_dev_alloc_transient(vm->dev, sizeof(*bind_ops) * op_count);
      if (!bind_ops) {
         mesa_loge("drm_panthor_vm_bind_op[%d] array allocation failed",
                   op_count);
         goto out_free_sync_ops;
      }
   } else {
      bind_ops = bind_ops_storage;
      memset(bind_ops, 0, sizeof(*bind_ops) * op_count);
   }

   struct drm_panthor_vm_bind req = {
      .vm_id = vm->handle,
      .flags =
         mode != PAN_KMOD_VM_OP_MODE_IMMEDIATE ? DRM_PANTHOR_VM_BIND_ASYNC : 0,
      .ops = DRM_PANTHOR_OBJ_ARRAY(op_count, bind_ops),
   };

   uint64_t vm_orig_sync_point = 0, vm_new_sync_point = 0;

   if (track_activity)
      vm_orig_sync_point = vm_new_sync_point = panthor_kmod_vm_sync_lock(vm);

   for (uint32_t i = 0; i < op_count; i++) {
      uint64_t signal_vm_point = 0;
      uint32_t op_sync_cnt = 0;

      if (async && track_activity) {
         signal_vm_point = ++vm_new_sync_point;
         op_sync_cnt++;
         sync_ops[syncop_ptr++] = (struct drm_panthor_sync_op){
            .flags = DRM_PANTHOR_SYNC_OP_SIGNAL |
                     DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ,
            .handle = panthor_vm->sync.handle,
            .timeline_value = signal_vm_point,
         };
      }

      for (uint32_t j = 0; j < ops[i].signal.count; j++) {
         sync_ops[syncop_ptr++] = (struct drm_panthor_sync_op){
            .flags = DRM_PANTHOR_SYNC_OP_SIGNAL |
                     (!ops[i].signal.array[j].point
                         ? DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_SYNCOBJ
                         : DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ),
            .handle = ops[i].signal.array[j].handle,
            .timeline_value = ops[i].signal.array[j].point,
         };
      }
      op_sync_cnt += ops[i].signal.count;

      if (mode == PAN_KMOD_VM_OP_MODE_DEFER_TO_NEXT_IDLE_POINT) {
         op_sync_cnt++;
         sync_ops[syncop_ptr++] = (struct drm_panthor_sync_op){
            .flags = DRM_PANTHOR_SYNC_OP_WAIT |
                     DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ,
            .handle = panthor_vm->sync.handle,
            .timeline_value = vm_orig_sync_point,
         };

         if (auto_va && ops[i].type == PAN_KMOD_VM_OP_TYPE_UNMAP &&
             ops[i].va.size) {
            struct panthor_kmod_va_collect *va_collect = cur_va_collect;

            assert(&va_collect->node != &va_collect_list);
            assert(signal_vm_point);
            va_collect->sync_point = signal_vm_point;
            va_collect->va = ops[i].va.start;
            va_collect->size = ops[i].va.size;

            cur_va_collect = list_entry(cur_va_collect->node.next,
                                        struct panthor_kmod_va_collect, node);
         }
      }

      for (uint32_t j = 0; j < ops[i].wait.count; j++) {
         sync_ops[syncop_ptr++] = (struct drm_panthor_sync_op){
            .flags = DRM_PANTHOR_SYNC_OP_WAIT |
                     (!ops[i].wait.array[j].point
                         ? DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_SYNCOBJ
                         : DRM_PANTHOR_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ),
            .handle = ops[i].wait.array[j].handle,
            .timeline_value = ops[i].wait.array[j].point,
         };
      }
      op_sync_cnt += ops[i].wait.count;

      bind_ops[i].syncs = (struct drm_panthor_obj_array)DRM_PANTHOR_OBJ_ARRAY(
         op_sync_cnt, op_sync_cnt ? &sync_ops[syncop_ptr - op_sync_cnt] : NULL);

      if (ops[i].type == PAN_KMOD_VM_OP_TYPE_MAP) {
         bind_ops[i].flags = DRM_PANTHOR_VM_BIND_OP_TYPE_MAP;
         bind_ops[i].size = ops[i].va.size;
         if (!(ops[i].flags & PAN_KMOD_VM_OP_OP_MAP_SPARSE)) {
            bind_ops[i].bo_handle = ops[i].map.bo->handle;
            bind_ops[i].bo_offset = ops[i].map.bo_offset;
         }

         if (ops[i].va.start == PAN_KMOD_VM_MAP_AUTO_VA) {
            bind_ops[i].va = panthor_kmod_vm_alloc_va(panthor_vm, ops[i].map.bo,
                                                      bind_ops[i].size);
            if (!bind_ops[i].va) {
               mesa_loge("VA allocation failed");
               ret = -1;
               goto out_update_vas;
            }
         } else {
            bind_ops[i].va = ops[i].va.start;
         }

         if (!(ops[i].flags & PAN_KMOD_VM_OP_OP_MAP_SPARSE)) {
            if (ops[i].map.bo->flags & PAN_KMOD_BO_FLAG_EXECUTABLE)
               bind_ops[i].flags |= DRM_PANTHOR_VM_BIND_OP_MAP_READONLY;
            else
               bind_ops[i].flags |= DRM_PANTHOR_VM_BIND_OP_MAP_NOEXEC;

            if (ops[i].map.bo->flags & PAN_KMOD_BO_FLAG_GPU_UNCACHED)
               bind_ops[i].flags |= DRM_PANTHOR_VM_BIND_OP_MAP_UNCACHED;
         } else {
            bind_ops[i].flags |= DRM_PANTHOR_VM_BIND_OP_MAP_NOEXEC;
            bind_ops[i].flags |= DRM_PANTHOR_VM_BIND_OP_MAP_SPARSE;
         }

      } else if (ops[i].type == PAN_KMOD_VM_OP_TYPE_UNMAP) {
         bind_ops[i].flags = DRM_PANTHOR_VM_BIND_OP_TYPE_UNMAP;
         bind_ops[i].va = ops[i].va.start;
         bind_ops[i].size = ops[i].va.size;
      } else {
         assert(ops[i].type == PAN_KMOD_VM_OP_TYPE_SYNC_ONLY);
         bind_ops[i].flags = DRM_PANTHOR_VM_BIND_OP_TYPE_SYNC_ONLY;
      }
   }

   /* Requests with no VM_BIND updates may be emitted as SYNC_ONLY. Such
    * operations require at least one sync object, otherwise the kernel
    * rejects the VM_BIND ioctl.
    */
   ret = panthor_kmod_ioctl(vm->dev, DRM_IOCTL_PANTHOR_VM_BIND, &req);
   if (ret)
      mesa_loge("DRM_IOCTL_PANTHOR_VM_BIND failed (err=%d)", errno);

   if (!ret && va_collect_cnt) {
      assert(&cur_va_collect->node == &va_collect_list);
      simple_mtx_lock(&panthor_vm->auto_va.lock);
      list_splicetail(&va_collect_list, &panthor_vm->auto_va.gc_list);
      list_inithead(&va_collect_list);
      simple_mtx_unlock(&panthor_vm->auto_va.lock);
   }

out_update_vas:
   if (track_activity) {
      panthor_kmod_vm_sync_unlock(vm,
                                  ret ? vm_orig_sync_point : vm_new_sync_point);
   }

   for (uint32_t i = 0; i < op_count; i++) {
      if (ops[i].type == PAN_KMOD_VM_OP_TYPE_MAP &&
          ops[i].va.start == PAN_KMOD_VM_MAP_AUTO_VA) {
         if (!ret) {
            ops[i].va.start = bind_ops[i].va;
         } else if (bind_ops[i].va != 0) {
            panthor_kmod_vm_free_va(panthor_vm, bind_ops[i].va,
                                    bind_ops[i].size);
         }
      }

      if (ops[i].type == PAN_KMOD_VM_OP_TYPE_UNMAP && auto_va && !async &&
          !ret) {
         panthor_kmod_vm_free_va(panthor_vm, bind_ops[i].va, bind_ops[i].size);
      }
   }

   if (bind_ops != bind_ops_storage)
      pan_kmod_dev_free(vm->dev, bind_ops);

out_free_sync_ops:
   if (sync_ops != sync_ops_storage)
      pan_kmod_dev_free(vm->dev, sync_ops);

out_free_va_collect:
   list_for_each_entry_safe(struct panthor_kmod_va_collect, va_collect,
                            &va_collect_list, node) {
      list_del(&va_collect->node);
      pan_kmod_dev_free(vm->dev, va_collect);
   }

   return ret;
}

static enum pan_kmod_vm_state
panthor_kmod_vm_query_state(struct pan_kmod_vm *vm)
{
   struct drm_panthor_vm_get_state query = {.vm_id = vm->handle};
   int ret = panthor_kmod_ioctl(vm->dev, DRM_IOCTL_PANTHOR_VM_GET_STATE,
                                &query);

   if (ret || query.state == DRM_PANTHOR_VM_STATE_UNUSABLE)
      return PAN_KMOD_VM_FAULTY;

   return PAN_KMOD_VM_USABLE;
}

uint32_t
panthor_kmod_vm_sync_handle(struct pan_kmod_vm *vm)
{
   struct panthor_kmod_vm *panthor_vm = pan_vm_to_panthor_vm(vm);

   assert(vm->flags & PAN_KMOD_VM_FLAG_TRACK_ACTIVITY);
   return panthor_vm->sync.handle;
}

uint64_t
panthor_kmod_vm_sync_lock(struct pan_kmod_vm *vm)
{
   struct panthor_kmod_vm *panthor_vm = pan_vm_to_panthor_vm(vm);

   assert(vm->flags & PAN_KMOD_VM_FLAG_TRACK_ACTIVITY);

   simple_mtx_lock(&panthor_vm->sync.lock);
   return panthor_vm->sync.point;
}

void
panthor_kmod_vm_sync_unlock(struct pan_kmod_vm *vm, uint64_t new_sync_point)
{
   struct panthor_kmod_vm *panthor_vm = pan_vm_to_panthor_vm(vm);

   assert(vm->flags & PAN_KMOD_VM_FLAG_TRACK_ACTIVITY);
   assert(new_sync_point >= panthor_vm->sync.point);

   /* Check that the new syncpoint has a fence attached to it. */
   assert(new_sync_point == panthor_vm->sync.point ||
          pan_kmod_sync_timeline_wait(
             vm->dev, &panthor_vm->sync.handle, &new_sync_point, 1, 0,
             DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE, NULL) >= 0);

   panthor_vm->sync.point = new_sync_point;
   simple_mtx_unlock(&panthor_vm->sync.lock);
}

uint32_t
panthor_kmod_get_flush_id(const struct pan_kmod_dev *dev)
{
   struct panthor_kmod_dev *panthor_dev = pan_dev_to_panthor_dev(dev);

   return *(panthor_dev->flush_id);
}

const struct drm_panthor_csif_info *
panthor_kmod_get_csif_props(const struct pan_kmod_dev *dev)
{
   struct panthor_kmod_dev *panthor_dev = pan_dev_to_panthor_dev(dev);

   return &panthor_dev->props.csif;
}

static uint64_t
panthor_kmod_query_timestamp(const struct pan_kmod_dev *dev)
{
   if (!pan_kmod_driver_version_at_least(&dev->driver, 1, 1))
      return 0;

   struct drm_panthor_timestamp_info timestamp_info = {};

   struct drm_panthor_dev_query query = (struct drm_panthor_dev_query){
      .type = DRM_PANTHOR_DEV_QUERY_TIMESTAMP_INFO,
      .size = sizeof(timestamp_info),
      .pointer = (uint64_t)(uintptr_t)&timestamp_info,
   };

   int ret = panthor_kmod_ioctl(dev, DRM_IOCTL_PANTHOR_DEV_QUERY, &query);
   if (ret) {
      mesa_loge("DRM_IOCTL_PANTHOR_DEV_QUERY failed (err=%d)", errno);
      return 0;
   }

   return timestamp_info.current_timestamp;
}

static void
panthor_kmod_bo_label(struct pan_kmod_dev *dev, struct pan_kmod_bo *bo, const char *label)
{
   char truncated_label[PANTHOR_BO_LABEL_MAXLEN];

   if (!pan_kmod_driver_version_at_least(&dev->driver, 1, 4))
      return;

    if (strnlen(label, PANTHOR_BO_LABEL_MAXLEN) == PANTHOR_BO_LABEL_MAXLEN) {
      strncpy(truncated_label, label, PANTHOR_BO_LABEL_MAXLEN - 1);
      truncated_label[PANTHOR_BO_LABEL_MAXLEN - 1] = '\0';
      label = truncated_label;
   }

   struct drm_panthor_bo_set_label set_label = (struct drm_panthor_bo_set_label) {
      .handle = bo->handle,
      .label = (uint64_t)(uintptr_t)label,
   };

   int ret = panthor_kmod_ioctl(dev, DRM_IOCTL_PANTHOR_BO_SET_LABEL, &set_label);
   if (ret)
      mesa_loge("DRM_IOCTL_PANTHOR_BO_SET_LABEL failed (err=%d)", errno);
}

const struct pan_kmod_ops panthor_kmod_ops = {
   .dev_create = panthor_kmod_dev_create,
   .dev_destroy = panthor_kmod_dev_destroy,
   .dev_query_user_va_range = panthor_kmod_dev_query_user_va_range,
   .bo_alloc = panthor_kmod_bo_alloc,
   .bo_free = panthor_kmod_bo_free,
   .bo_import = panthor_kmod_bo_import,
   .bo_export = panthor_kmod_bo_export,
   .bo_mmap = panthor_kmod_bo_mmap,
   .bo_wait = panthor_kmod_bo_wait,
   .flush_bo_map_syncs = panthor_kmod_flush_bo_map_syncs,
   .vm_create = panthor_kmod_vm_create,
   .vm_destroy = panthor_kmod_vm_destroy,
   .vm_bind = panthor_kmod_vm_bind,
   .vm_query_state = panthor_kmod_vm_query_state,
   .query_timestamp = panthor_kmod_query_timestamp,
   .bo_set_label = panthor_kmod_bo_label,
};


#ifdef HAVE_PANFROST_VDRM
#include "drm-uapi/virtgpu_drm.h"
#include "panthor_proto.h"
#include "vdrm.h"

#define panthor_dev_to_vdrm_dev(dev) backend_dev_to_backend_vdrm_dev(panthor, dev)
#define pan_dev_to_vdrm_dev(dev)     pan_dev_to_backend_vdrm_dev(panthor, dev)
#define pan_dev_to_vdrm_conn(dev)    pan_dev_to_vdrm_dev(dev)->vdrm_conn
#define pan_bo_to_vdrm_bo(bo)        pan_bo_to_backend_vdrm_bo(panthor, bo)
#define PANTHOR_CCMD(cmd, len)       PAN_CCMD(PANTHOR, cmd, len)
#define PANTHOR_VDRM_SEND_REQ_VAR_RSP(dev, CMD, cmd, rsp, payload_len, ...) \
         PAN_KMOD_VDRM_SEND_REQ_VAR_RSP(PANTHOR, panthor, dev, CMD, cmd, rsp, payload_len, __VA_ARGS__)
#define PANTHOR_PTR_TO_VAR(type, var_name, pointer) \
         CONCAT2(struct drm_panthor_, type ) var_name = \
         (CONCAT2(struct drm_panthor_, type) *) (pointer)
#define REPLACE_BO_HANDLE(dev, type, handle, args)                         \
    do {                                                                   \
        struct panthor_vdrm_device *vdev = panthor_dev_to_vdrm_dev(dev);   \
        struct vdrm_device *vdrm_dev = vdev->vdrm_conn->vdrm;              \
        struct CONCAT2(drm_panthor_, type) *type = args;                   \
        int res_id = type->handle;                                         \
        type->handle = vdrm_handle_to_res_id(vdrm_dev, res_id);            \
    } while(0)
#define PANTHOR_MAX_RINGS 32


struct panthor_vdrm_device {
   struct panthor_kmod_dev panthor_dev;
   struct pan_kmod_vdrm_connection *vdrm_conn;
};

struct panthor_vdrm_bo {
   struct panthor_kmod_bo panthor_bo;
   /* Blob id used to create the blob on the host */
   uint32_t blob_id;
   /* Resource identification on host */
   uint32_t res_id;
};


const struct pan_kmod_ops panthor_virtio_gpu_kmod_ops;
const struct pan_kmod_ops panthor_vpipe_kmod_ops;
static uint32_t dummy_flush_id = 0; // This will be handled by virglrenderer

PAN_KMOD_VDRM_DEFINE_CONNECTION_LIST(conn_list);

// Panthor Vdrm common functions
static int
panthor_vdrm_simple_ioctl(const struct panthor_kmod_dev *dev,
                          unsigned long cmd, void *args)
{
   struct panthor_vdrm_device *vdrm_dev = panthor_dev_to_vdrm_dev(dev);
   unsigned req_len = sizeof(struct panthor_ccmd_ioctl_simple_req);
   unsigned rsp_len = sizeof(struct panthor_ccmd_ioctl_simple_rsp);
   bool sync = !!(cmd & IOC_OUT);
   int err;

   req_len += _IOC_SIZE(cmd);
   if (cmd & IOC_OUT)
      rsp_len += _IOC_SIZE(cmd);

   uint8_t buf[req_len];
   struct panthor_ccmd_ioctl_simple_req *req = (void *)(uintptr_t)buf;
   struct panthor_ccmd_ioctl_simple_rsp *rsp;

   req->hdr = PANTHOR_CCMD(IOCTL_SIMPLE, req_len);
   req->cmd = cmd;
   memcpy(req->payload, args, _IOC_SIZE(cmd));

   rsp = vdrm_alloc_rsp(vdrm_dev->vdrm_conn->vdrm, &req->hdr, rsp_len);

   err = vdrm_send_req(vdrm_dev->vdrm_conn->vdrm, &req->hdr, sync);
   if (err)
      return errno;

   if (cmd & IOC_OUT) {
      memcpy(args, rsp->payload, _IOC_SIZE(cmd));
      return rsp->ret;
   }

   return 0;
}

static int
panthor_vdrm_dev_query(const struct pan_kmod_dev *dev,
                       struct drm_panthor_dev_query *query)
{
   assert(query->size || !query->pointer);

   size_t pay_len = query->size ? query->size : sizeof(uint32_t);
   pay_len = align(pay_len, 8);
   struct panthor_ccmd_dev_query_rsp *rsp;
   int ret = PANTHOR_VDRM_SEND_REQ_VAR_RSP(dev, DEV_QUERY, dev_query, rsp, pay_len,
                                           .type = query->type,
                                           // In the virglrenderer side, .size == 0
                                           // means we want retrieve the type size
                                           .size = query->pointer ? query->size : 0
                                          );

   if (ret)
      return ret;
   if (rsp->ret)
      return rsp->ret;

   if (query->pointer)
      memcpy((void *)query->pointer, &rsp->payload, MIN2(query->size, rsp->payload_size));
   else
      memcpy(&query->size, &rsp->payload, sizeof(uint32_t));


   return 0;
}

static int
panthor_vdrm_vm_bind(const struct pan_kmod_dev *dev,
                     struct drm_panthor_vm_bind *vm_bind)
{
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(dev);
   struct vdrm_device *vdrm = vdrm_conn->vdrm;
   PANTHOR_PTR_TO_VAR(vm_bind_op, *op_src, vm_bind->ops.array);
   for (uint32_t i = 0; i < vm_bind->ops.count; i++) {
      if (op_src[i].syncs.count)
         return -EINVAL;
   }

   size_t payload_size = vm_bind->ops.count * vm_bind->ops.stride;

   /* Allocate combined buffer (fixed request + variable payload) */
   unsigned req_len = sizeof(struct panthor_ccmd_vm_bind_req) + payload_size;
   req_len = align(req_len, 8);
   struct panthor_ccmd_vm_bind_req *req = calloc(1, req_len);
   if (!req)
      return -ENOMEM;

   /* Initialize fixed request header */
   req->hdr = PANTHOR_CCMD(VM_BIND, req_len);
   req->vm_id = vm_bind->vm_id;
   req->flags = vm_bind->flags;
   req->ops_stride = vm_bind->ops.stride;
   req->ops_count = vm_bind->ops.count;

   /* Serialize all vm_bind_op entries into payload */
   PANTHOR_PTR_TO_VAR(vm_bind_op, *ops_dst, req->payload);
   for (uint32_t i = 0; i < vm_bind->ops.count; i++) {
      ops_dst[i] = op_src[i]; // Copy everything
      if (op_src[i].bo_handle)
         ops_dst[i].bo_handle = vdrm_handle_to_res_id(vdrm, op_src[i].bo_handle);
   }

   /* Send request via vdrm and receive response */
   struct panthor_ccmd_vm_bind_rsp *rsp;
   rsp = vdrm_alloc_rsp(vdrm, &req->hdr, sizeof(*rsp));
   int ret = vdrm_send_req(vdrm, &req->hdr, true);
   free(req);

   return ret ? ret : rsp->ret;
}

static int
panthor_vdrm_vm_bind_async(const struct pan_kmod_dev *dev,
                           struct drm_panthor_vm_bind *vm_bind)
{
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(dev);
   struct drm_virtgpu_execbuffer_syncobj *syncobj_out = NULL;
   struct drm_virtgpu_execbuffer_syncobj *syncobj_in = NULL;
   size_t in_syncobjs_count = 0, out_syncobjs_count = 0;
   struct vdrm_device *vdrm = vdrm_conn->vdrm;
   int ret = -ENOMEM;

   PANTHOR_PTR_TO_VAR(vm_bind_op, *op_src, vm_bind->ops.array);

   if (!(vm_bind->flags & DRM_PANTHOR_VM_BIND_ASYNC))
      return -EINVAL;

   /* Measure the syncobj_{out,in} size across all ops */
   for (uint32_t i = 0; i < vm_bind->ops.count; i++) {
      PANTHOR_PTR_TO_VAR(sync_op, *sync, op_src[i].syncs.array);
      size_t cur_in_count = 0, cur_out_count = 0;

      for (uint32_t j = 0; j < op_src[i].syncs.count; j++) {
         if (sync[j].flags & DRM_PANTHOR_SYNC_OP_SIGNAL)
            cur_out_count++;
         else
            cur_in_count++;
      }
      in_syncobjs_count = MAX2(in_syncobjs_count, cur_in_count);
      out_syncobjs_count = MAX2(out_syncobjs_count, cur_out_count);
   }

   /* Allocate syncobj arrays */
   syncobj_out = malloc(out_syncobjs_count * sizeof(*syncobj_out));
   if (!syncobj_out)
      goto syncobj_out_fail;
   syncobj_in = malloc(in_syncobjs_count * sizeof(*syncobj_in));
   if (!syncobj_in)
      goto syncobj_in_fail;

   /* Process each vm_bind_op individually via vdrm_execbuf */
   size_t payload_size = vm_bind->ops.stride;
   unsigned req_len = sizeof(struct panthor_ccmd_vm_bind_req) + payload_size;
   req_len = align(req_len, 8);
   struct panthor_ccmd_vm_bind_req *req = calloc(1, req_len);
   if (!req)
      goto req_alloc_fail;

   /* Initialize fixed request header */
   req->hdr = PANTHOR_CCMD(VM_BIND_ASYNC, req_len);
   req->vm_id = vm_bind->vm_id;
   req->flags = vm_bind->flags;
   req->ops_stride = vm_bind->ops.stride;
   req->ops_count = 1;

   /* Copy and process each op */
   PANTHOR_PTR_TO_VAR(vm_bind_op, *ops_dst, req->payload);
   for (uint32_t i = 0; i < vm_bind->ops.count; i++) {
      size_t cur_in = 0, cur_out = 0;

      /* Copy op to payload */
      ops_dst[0].flags = op_src[i].flags;
      if (op_src[i].bo_handle)
         ops_dst[0].bo_handle = vdrm_handle_to_res_id(vdrm, op_src[i].bo_handle);
      else
         ops_dst[0].bo_handle = 0;
      ops_dst[0].bo_offset = op_src[i].bo_offset;
      ops_dst[0].va = op_src[i].va;
      ops_dst[0].size = op_src[i].size;
      // Rest equal to 0

      /* Collect syncobjs from this op's sync array */
      PANTHOR_PTR_TO_VAR(sync_op, *sync, op_src[i].syncs.array);
      for (uint32_t j = 0; j < op_src[i].syncs.count; j++) {
         if (sync[j].flags & DRM_PANTHOR_SYNC_OP_SIGNAL) {
            syncobj_out[cur_out].point = sync[j].timeline_value;
            syncobj_out[cur_out].handle = sync[j].handle;
            syncobj_out[cur_out].flags = 0;
            cur_out++;
         } else {
            syncobj_in[cur_in].point = sync[j].timeline_value;
            syncobj_in[cur_in].handle = sync[j].handle;
            syncobj_in[cur_in].flags = 0;
            cur_in++;
         }
      }

      /* Fill the execbuf_param */
      struct vdrm_execbuf_params execbuf_param = {
         .req = &req->hdr,
         .handles = op_src[i].bo_handle ? &op_src[i].bo_handle : NULL,
         .num_handles = op_src[i].bo_handle ? 1 : 0,
         .in_syncobjs = syncobj_in,
         .num_in_syncobjs = cur_in,
         .out_syncobjs = syncobj_out,
         .num_out_syncobjs = cur_out,
         /* VM_BIND_ASYNC does not carry a queue index. */
         .ring_idx = 0,
      };

      /* Send exec */
      ret = vdrm_execbuf(vdrm, &execbuf_param);
      if (ret)
         break;
   }

   free(req);
req_alloc_fail:
   free(syncobj_in);
syncobj_in_fail:
   free(syncobj_out);
syncobj_out_fail:
   return ret;
}

static int
panthor_vdrm_vm_bind_router(const struct pan_kmod_dev *dev,
                            struct drm_panthor_vm_bind *vm_bind)
{
   if (vm_bind->flags & DRM_PANTHOR_VM_BIND_ASYNC)
      return panthor_vdrm_vm_bind_async(dev, vm_bind);

   return panthor_vdrm_vm_bind(dev, vm_bind);
}

static int
panthor_vdrm_bo_label(const struct pan_kmod_dev *dev,
                      struct drm_panthor_bo_set_label *set_label)
{
   unsigned label_size = strnlen((void *)set_label->label, 4096) + 1;
   unsigned req_len = sizeof(struct panthor_ccmd_bo_set_label_req) + label_size;
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(dev);
   struct vdrm_device *vdrm = vdrm_conn->vdrm;

   req_len = align(req_len, 8);
   struct panthor_ccmd_bo_set_label_req *req = malloc(req_len);
   if (!req)
      return -ENOMEM;

   req->hdr = PANTHOR_CCMD(BO_SET_LABEL, req_len);
   req->res_id = vdrm_handle_to_res_id(vdrm, set_label->handle);
   memcpy(req->label, (void *)set_label->label, label_size);

   int ret = vdrm_send_req(vdrm, &req->hdr, false);
   free(req);

   return ret;
}

static int
panthor_vdrm_group_create(const struct pan_kmod_dev *dev,
                          struct drm_panthor_group_create *group_create)
{
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(dev);
   struct panthor_ccmd_group_create_rsp *rsp;
   struct vdrm_device *vdrm = vdrm_conn->vdrm;

   unsigned payload_size = group_create->queues.count * group_create->queues.stride;
   unsigned req_len = sizeof(struct panthor_ccmd_group_create_req) + payload_size;
   req_len = align(req_len, 8);
   struct panthor_ccmd_group_create_req *req = calloc(1, req_len);
   if (!req)
      return -ENOMEM;

   req->hdr = PANTHOR_CCMD(GROUP_CREATE, req_len);
   req->max_compute_cores = group_create->max_compute_cores;
	req->max_fragment_cores = group_create->max_fragment_cores;
	req->max_tiler_cores = group_create->max_tiler_cores;
	req->priority = group_create->priority;
	req->compute_core_mask = group_create->compute_core_mask;
	req->fragment_core_mask = group_create->fragment_core_mask;
	req->tiler_core_mask = group_create->tiler_core_mask;
	req->vm_id = group_create->vm_id;
   req->queue_stride = group_create->queues.stride;
   req->queue_count = group_create->queues.count;

   PANTHOR_PTR_TO_VAR(queue_create, *src_queue, group_create->queues.array);
   for (size_t i = 0; i < group_create->queues.count; i++)
      req->queues[i] = src_queue[i];

   rsp = vdrm_alloc_rsp(vdrm, &req->hdr, sizeof(*rsp));
   int ret = vdrm_send_req(vdrm, &req->hdr, true);
   free(req);

   if (ret)
      return ret;
   if (rsp->ret)
      return rsp->ret;

   group_create->group_handle = rsp->group_handle;

   return 0;
}

static int
panthor_vdrm_group_submit(const struct pan_kmod_dev *dev,
                          struct drm_panthor_group_submit *group_submit)
{
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(dev);
   struct drm_virtgpu_execbuffer_syncobj *syncobj_out = NULL;
   struct drm_virtgpu_execbuffer_syncobj *syncobj_in = NULL;
   struct vdrm_device *vdrm = vdrm_conn->vdrm;
   const size_t queue_count = group_submit->queue_submits.count;
   const size_t queue_stride = group_submit->queue_submits.stride;
   size_t in_syncobjs_count = 0, out_syncobjs_count = 0;
   int ret = -ENOMEM;

   if (queue_stride < sizeof(struct drm_panthor_queue_submit))
      return -EINVAL;

   for (uint32_t i = 0; i < queue_count; i++) {
      PANTHOR_PTR_TO_VAR(queue_submit, *queue_src,
                         (uint8_t *)group_submit->queue_submits.array +
                            i * queue_stride);
      PANTHOR_PTR_TO_VAR(sync_op, *sync, queue_src->syncs.array);

      for (uint32_t j = 0; j < queue_src->syncs.count; j++) {
         if (sync[j].flags & DRM_PANTHOR_SYNC_OP_SIGNAL)
            out_syncobjs_count++;
         else
            in_syncobjs_count++;
      }
   }

   size_t payload_size = queue_count * queue_stride;
   unsigned req_len = sizeof(struct panthor_ccmd_group_submit_req) + payload_size;
   req_len = align(req_len, 8);

   if (out_syncobjs_count) {
      syncobj_out = malloc(out_syncobjs_count * sizeof(*syncobj_out));
   }
   if (out_syncobjs_count && !syncobj_out)
      goto syncobj_out_fail;
   if (in_syncobjs_count)
      syncobj_in = malloc(in_syncobjs_count * sizeof(*syncobj_in));
   if (in_syncobjs_count && !syncobj_in)
      goto syncobj_in_fail;
   struct panthor_ccmd_group_submit_req *req = calloc(1, req_len);
   if (!req)
      goto req_alloc_fail;

   /* Initialize fixed request header */
   req->hdr = PANTHOR_CCMD(GROUP_SUBMIT, req_len);
   req->group_handle = group_submit->group_handle;
   req->queues_stride = queue_stride;

   for (uint32_t i = 0; i < queue_count; i++) {
      PANTHOR_PTR_TO_VAR(queue_submit, *queue_src,
                         (uint8_t *)group_submit->queue_submits.array +
                            i *queue_stride);
      bool queue_seen = false;

      for (uint32_t j = 0; j < i; j++) {
         PANTHOR_PTR_TO_VAR(queue_submit, *previous_queue,
                            (uint8_t *)group_submit->queue_submits.array +
                               j * queue_stride);
         if (previous_queue->queue_index == queue_src->queue_index) {
            queue_seen = true;
            break;
         }
      }

      if (queue_seen)
         continue;

      size_t cur_in = 0, cur_out = 0;
      uint32_t batch_count = 0;

      for (uint32_t j = i; j < queue_count; j++) {
         PANTHOR_PTR_TO_VAR(queue_submit, *source_queue,
                            (uint8_t *)group_submit->queue_submits.array +
                               j * queue_stride);
         if (source_queue->queue_index != queue_src->queue_index)
            continue;

         PANTHOR_PTR_TO_VAR(queue_submit, *queue_dst,
                            req->payload + batch_count * queue_stride);
         memcpy(queue_dst, source_queue, queue_stride);
         queue_dst->syncs.array = 0;
         batch_count++;

         PANTHOR_PTR_TO_VAR(sync_op, *sync, source_queue->syncs.array);
         for (uint32_t k = 0; k < source_queue->syncs.count; k++) {
            if (sync[k].flags & DRM_PANTHOR_SYNC_OP_SIGNAL) {
               syncobj_out[cur_out++] = (struct drm_virtgpu_execbuffer_syncobj) {
                  .point = sync[k].timeline_value,
                  .handle = sync[k].handle,
               };
            } else {
               syncobj_in[cur_in++] = (struct drm_virtgpu_execbuffer_syncobj) {
                  .point = sync[k].timeline_value,
                  .handle = sync[k].handle,
               };
            }
         }
      }

      int payload_size = batch_count * queue_stride;
      req->queues_count = batch_count;
      req->hdr.len = align(sizeof(*req) + payload_size, 8);

      /* The ring 0 is reserved to CPU synchronization. */
      uint32_t ring_idx = queue_src->queue_index;
      ring_idx = ring_idx == PANTHOR_MAX_RINGS ? 1 : ring_idx + 1;

      struct vdrm_execbuf_params execbuf_param = {
         .req = &req->hdr,
         .in_syncobjs = syncobj_in,
         .num_in_syncobjs = cur_in,
         .out_syncobjs = syncobj_out,
         .num_out_syncobjs = cur_out,
         .ring_idx = ring_idx,
      };

      ret = vdrm_execbuf(vdrm, &execbuf_param);
      if (ret)
         break;
   }

   free(req);
req_alloc_fail:
   free(syncobj_in);
syncobj_in_fail:
   free(syncobj_out);
syncobj_out_fail:
   return ret;
}

static struct pan_kmod_bo *
panthor_vdrm_bo_alloc(struct pan_kmod_dev *dev,
                      struct pan_kmod_vm *exclusive_vm, uint64_t size,
                      uint32_t flags)
{
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(dev);
   struct vdrm_device *vdrm = vdrm_conn->vdrm;
   uint32_t blob_flags = 0;

   /* We don't support allocating on-fault. */
   if (flags & PAN_KMOD_BO_FLAG_ALLOC_ON_FAULT) {
      mesa_loge("panthor_kmod doesn't support PAN_KMOD_BO_FLAG_ALLOC_ON_FAULT");
      return NULL;
   }

   if (!(flags & PAN_KMOD_BO_FLAG_NO_MMAP))
      blob_flags |= VIRTGPU_BLOB_FLAG_USE_MAPPABLE;

   /* If non-NULL, the buffer object can only by mapped on this VM. Typical
    * the case for all internal/non-shareable buffers
    */
   blob_flags |= VIRTGPU_BLOB_FLAG_USE_SHAREABLE;
   if (vdrm->supports_cross_device)
      blob_flags |= VIRTGPU_BLOB_FLAG_USE_CROSS_DEVICE;

   struct panthor_vdrm_bo *vdrm_bo = pan_kmod_dev_alloc(dev, sizeof(*vdrm_bo));
   if (!vdrm_bo)
      return NULL;

   struct panthor_kmod_bo *pan_bo = &vdrm_bo->panthor_bo;
   uint32_t blob_id = p_atomic_inc_return(&vdrm_conn->next_blob_id);
   struct panthor_ccmd_bo_create_req req = {
      .hdr = PANTHOR_CCMD(BO_CREATE, sizeof(struct panthor_ccmd_bo_create_req)),
      .blob_id = blob_id,
      .size = ALIGN_POT(size, getpagesize()),
      .flags = to_panthor_bo_flags(flags),
      // Ignore exclusive-vm to not trigger error in the bo export
      .exclusive_vm_id = 0,
   };

   uint32_t handle = vdrm_bo_create(vdrm, size, blob_flags, blob_id, 0, &req.hdr);
   if (!handle)
      goto err_free_bo;

   /* For buffers we know will be shared, create our own syncobj. */
   int ret = pan_kmod_sync_create(dev, DRM_SYNCOBJ_CREATE_SIGNALED,
                              &pan_bo->sync.handle);
   if (ret) {
      mesa_loge("drmSyncobjCreate() failed (err=%d)", errno);
      goto err_close_bo;
   }

   pan_kmod_bo_init(&pan_bo->base, dev, NULL, req.size, flags, handle);
   pan_bo->sync.read_point = pan_bo->sync.write_point = 0;

   return &pan_bo->base;

err_close_bo:
   vdrm_bo_close(vdrm_conn->vdrm, handle);
err_free_bo:
   pan_kmod_dev_free(dev, pan_bo);
   return NULL;
}

static void
panthor_vdrm_bo_free(struct pan_kmod_bo *bo)
{
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(bo->dev);
   struct panthor_vdrm_bo *vdrm_bo = pan_bo_to_vdrm_bo(bo);

   if (!bo->exclusive_vm)
      pan_kmod_sync_destroy(bo->dev, vdrm_bo->panthor_bo.sync.handle);

   pan_kmod_bo_cleanup(bo);
   vdrm_bo_close(vdrm_conn->vdrm, bo->handle);
   pan_kmod_dev_free(bo->dev, vdrm_bo);
}

static struct pan_kmod_bo *
panthor_vdrm_bo_import(struct pan_kmod_dev *dev, uint32_t handle, uint64_t size)
{
   struct panthor_vdrm_bo *vdrm_bo = pan_kmod_dev_alloc(dev,sizeof(*vdrm_bo));
   if (!vdrm_bo)
      return NULL;

   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(dev);
   vdrm_bo->res_id = vdrm_handle_to_res_id(vdrm_conn->vdrm, handle);

   if (panthor_kmod_init_imported_bo(dev, &vdrm_bo->panthor_bo, handle, size))
      goto err_free_bo;

   return &vdrm_bo->panthor_bo.base;

err_free_bo:
   pan_kmod_dev_free(dev, vdrm_bo);
   return NULL;
}

static int
panthor_vdrm_bo_export(struct pan_kmod_bo *bo)
{
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(bo->dev);
   int fd = vdrm_bo_export_dmabuf(vdrm_conn->vdrm, bo->handle);
   if (fd < 0) {
      errno = EINVAL;
      return -errno;
   }

   if (panthor_kmod_bo_post_export(bo, fd)) {
      close(fd);
      return -1;
   }

   bo->flags |= PAN_KMOD_BO_FLAG_EXPORTED;
   return fd;
}

static void *
panthor_vdrm_bo_mmap(struct pan_kmod_bo *bo, int prot, int flags,
                     void *host_addr)
{
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(bo->dev);

   return vdrm_bo_map(vdrm_conn->vdrm, bo->handle, bo->size, host_addr);
}

static int
panthor_vdrm_bo_sync(const struct pan_kmod_dev *dev,
                     const struct drm_panthor_bo_sync *bo_sync)
{
   uint32_t payload_size = bo_sync->ops.stride * bo_sync->ops.count;
   struct vdrm_device *vdrm = pan_dev_to_vdrm_conn(dev)->vdrm;
   struct panthor_ccmd_group_create_rsp *rsp;
   struct panthor_ccmd_bo_sync_req *req;

   req = malloc(align(sizeof(*req) + payload_size, 8));
   if (!req)
      return -ENOMEM;

   req->hdr = PANTHOR_CCMD(BO_SYNC, sizeof(*req) + payload_size);
   req->ops_stride = bo_sync->ops.stride;
   req->ops_count = bo_sync->ops.count;
   memcpy(req->ops, (void *)bo_sync->ops.array, payload_size);

   for (size_t i = 0; i < bo_sync->ops.count; i++)
       req->ops[i].handle = vdrm_handle_to_res_id(vdrm, req->ops[i].handle);

   rsp = vdrm_alloc_rsp(vdrm, &req->hdr, sizeof(*rsp));
   int ret = vdrm_send_req(vdrm, &req->hdr, true);
   free(req);

   return ret ? ret : rsp->ret;
}

static inline int
panthor_vdrm_prime_fd_to_handle(struct pan_kmod_dev *dev, int fd,
                                uint32_t *handle)
{
   *handle = vdrm_dmabuf_to_handle(pan_dev_to_vdrm_conn(dev)->vdrm, fd);
   if (!*handle) {
      errno = EINVAL;
      return errno;
   }

   return 0;
}

static int
panthor_vdrm_ioctl(const struct panthor_kmod_dev *dev,
                   unsigned long cmd, void *args)
{
    switch (cmd) {
    case DRM_IOCTL_PANTHOR_VM_GET_STATE:
    case DRM_IOCTL_PANTHOR_VM_CREATE:
    case DRM_IOCTL_PANTHOR_VM_DESTROY:
    case DRM_IOCTL_PANTHOR_GROUP_DESTROY:
    case DRM_IOCTL_PANTHOR_GROUP_GET_STATE:
    case DRM_IOCTL_PANTHOR_TILER_HEAP_DESTROY:
    case DRM_IOCTL_PANTHOR_TILER_HEAP_CREATE:
    case DRM_IOCTL_PANTHOR_SET_USER_MMIO_OFFSET:
        return panthor_vdrm_simple_ioctl(dev, cmd, args);
    case DRM_IOCTL_PANTHOR_BO_QUERY_INFO:
        REPLACE_BO_HANDLE(dev, bo_query_info, handle, args);
        return panthor_vdrm_simple_ioctl(dev, cmd, args);
    case DRM_IOCTL_PANTHOR_BO_MMAP_OFFSET:
        REPLACE_BO_HANDLE(dev, bo_mmap_offset, handle, args);
        return panthor_vdrm_simple_ioctl(dev, cmd, args);
    case DRM_IOCTL_PANTHOR_BO_SET_LABEL:
       return panthor_vdrm_bo_label(&dev->base, args);
    case DRM_IOCTL_PANTHOR_BO_SYNC:
       return panthor_vdrm_bo_sync(&dev->base, args);
    case DRM_IOCTL_PANTHOR_DEV_QUERY:
       return panthor_vdrm_dev_query(&dev->base, args);
    case DRM_IOCTL_PANTHOR_VM_BIND:
       return panthor_vdrm_vm_bind_router(&dev->base, args);
    case DRM_IOCTL_PANTHOR_GROUP_CREATE:
       return panthor_vdrm_group_create(&dev->base, args);
    case DRM_IOCTL_PANTHOR_GROUP_SUBMIT:
       return panthor_vdrm_group_submit(&dev->base, args);
    default:
       mesa_loge("%lX ioctl not valid/supported\n", cmd);
       return -1;
    }
    return 0;
}

static int
kmod_dev_init(struct panthor_vdrm_device *pan_vdrm_dev,
              struct pan_kmod_driver *drv_info)
{
   struct panthor_kmod_dev *panthor_dev = &pan_vdrm_dev->panthor_dev;

   panthor_dev->flush_id = &dummy_flush_id;
   panthor_dev->ops = (struct panthor_kmod_ops) {
      .ioctl = panthor_vdrm_ioctl,
   };

   *drv_info = (struct pan_kmod_driver) {
      .version = {
         .major = pan_vdrm_dev->vdrm_conn->vdrm->caps.version_major,
         .minor = pan_vdrm_dev->vdrm_conn->vdrm->caps.version_minor,
      },
   };

   if (panthor_kmod_dev_info_query(panthor_dev, drv_info))
      return -1;

   if (panthor_kmod_dev_set_user_mmio_offset(panthor_dev, drv_info))
      return -1;

   panthor_dev_query_props(panthor_dev);

   return 0;
}


// Virtio-gpu specific functions
static struct pan_kmod_dev *
panthor_virtio_gpu_kmod_dev_create(int fd, uint32_t flags,
                                   const struct pan_kmod_allocator *allocator)
{
   struct panthor_vdrm_device *pan_vdrm_dev =
      pan_kmod_alloc(allocator, sizeof(*pan_vdrm_dev));
   if (!pan_vdrm_dev) {
      mesa_loge("failed to allocate a panthor_vdrm_device object");
      goto err_return_null;
   }

   pan_vdrm_dev->vdrm_conn = pan_kmod_vdrm_virtio_gpu_connect(fd,
         VIRTGPU_DRM_CONTEXT_PANTHOR, &conn_list, allocator);
   if (!pan_vdrm_dev->vdrm_conn)
      goto err_kmod_free;

   struct pan_kmod_driver drv_info;
   if (kmod_dev_init(pan_vdrm_dev, &drv_info))
      goto err_unref_vdrm_conn;

   struct panthor_kmod_dev *dev = &pan_vdrm_dev->panthor_dev;
   dev->ops.get_dmabuf_fd = panthor_kmod_native_get_dmabuf_fd;

   int ret = pan_kmod_dev_init(&dev->base, fd, flags, &drv_info,
                               allocator, &panthor_virtio_gpu_kmod_ops,
                               util_sync_provider_drm(fd));
   if (ret)
      goto err_unref_vdrm_conn;

   return &dev->base;

err_unref_vdrm_conn:
   pan_kmod_unref_vdrm_conn(allocator, pan_vdrm_dev->vdrm_conn, &conn_list);
err_kmod_free:
   pan_kmod_free(allocator, pan_vdrm_dev);
err_return_null:
   return NULL;
}

static void
panthor_virtio_gpu_dev_destroy(struct pan_kmod_dev *dev)
{
   struct panthor_vdrm_device *pan_vdrm_dev = pan_dev_to_vdrm_dev(dev);

   pan_kmod_unref_vdrm_conn(dev->allocator, pan_vdrm_dev->vdrm_conn,
                            &conn_list);
   pan_kmod_dev_cleanup(dev);
   pan_kmod_free(dev->allocator, pan_vdrm_dev);
}

const struct pan_kmod_ops panthor_virtio_gpu_kmod_ops = {
   .dev_create = panthor_virtio_gpu_kmod_dev_create,
   .dev_destroy = panthor_virtio_gpu_dev_destroy,
   .dev_query_user_va_range = panthor_kmod_dev_query_user_va_range,
   .bo_alloc = panthor_vdrm_bo_alloc,
   .bo_free = panthor_vdrm_bo_free,
   .bo_import = panthor_kmod_bo_import,
   .bo_export = panthor_vdrm_bo_export,
   .bo_mmap = panthor_vdrm_bo_mmap,
   .bo_wait = panthor_kmod_bo_wait,
   .flush_bo_map_syncs = panthor_kmod_flush_bo_map_syncs,
   .vm_create = panthor_kmod_vm_create,
   .vm_destroy = panthor_kmod_vm_destroy,
   .vm_bind = panthor_kmod_vm_bind,
   .vm_query_state = panthor_kmod_vm_query_state,
   .query_timestamp = panthor_kmod_query_timestamp,
   .bo_set_label = panthor_kmod_bo_label,
};


// Vpipe specific functions
static int
vpipe_get_dmabuf_fd(struct pan_kmod_bo *bo)
{
   struct pan_kmod_vdrm_connection *vdrm_conn = pan_dev_to_vdrm_conn(bo->dev);
   return vdrm_bo_export_dmabuf(vdrm_conn->vdrm, bo->handle);
}

static struct pan_kmod_dev *
panthor_vpipe_kmod_dev_create(int fd, uint32_t flags,
                              const struct pan_kmod_allocator *allocator)
{
   struct panthor_vdrm_device *pan_vdrm_dev =
      pan_kmod_alloc(allocator, sizeof(*pan_vdrm_dev));
   if (!pan_vdrm_dev) {
      mesa_loge("failed to allocate a panthor_vdrm_device object");
      return NULL;
   }

   pan_vdrm_dev->vdrm_conn =
      pan_kmod_alloc(allocator, sizeof(struct pan_kmod_vdrm_connection));
   if (!pan_vdrm_dev->vdrm_conn) {
      mesa_loge("failed to allocate a panthor_vdrm_device object");
      goto err_free_pan_vdrm_dev;
   }

   pan_vdrm_dev->vdrm_conn->vdrm =
      vdrm_device_connect(-1, VIRTGPU_DRM_CONTEXT_PANTHOR);
   if (!pan_vdrm_dev->vdrm_conn->vdrm)
      goto err_free_vdrm_conn;

   pan_vdrm_dev->vdrm_conn->next_blob_id = 0;
   struct pan_kmod_driver drv_info;
   if (kmod_dev_init(pan_vdrm_dev, &drv_info))
      goto kmod_init_fail;

   struct panthor_kmod_dev *dev = &pan_vdrm_dev->panthor_dev;
   dev->ops.get_dmabuf_fd = vpipe_get_dmabuf_fd;

   int ret = pan_kmod_dev_init(&dev->base, fd, flags, &drv_info,
                               allocator, &panthor_vpipe_kmod_ops,
                               vdrm_vpipe_get_sync(pan_vdrm_dev->vdrm_conn->vdrm));
   if (ret)
      goto kmod_init_fail;

   return &dev->base;

kmod_init_fail:
   vdrm_device_close(pan_vdrm_dev->vdrm_conn->vdrm);
err_free_vdrm_conn:
   pan_kmod_free(allocator, pan_vdrm_dev->vdrm_conn);
err_free_pan_vdrm_dev:
   pan_kmod_free(allocator, pan_vdrm_dev);
   return NULL;
}

static void
panthor_vpipe_dev_destroy(struct pan_kmod_dev *dev)
{
   struct panthor_vdrm_device *pan_vdrm_dev = pan_dev_to_vdrm_dev(dev);

   vdrm_device_close(pan_vdrm_dev->vdrm_conn->vdrm);
   pan_kmod_dev_cleanup(dev);
   pan_kmod_free(dev->allocator, pan_vdrm_dev->vdrm_conn);
   pan_kmod_free(dev->allocator, pan_vdrm_dev);
}

const struct pan_kmod_ops panthor_vpipe_kmod_ops = {
   .dev_create = panthor_vpipe_kmod_dev_create,
   .dev_destroy = panthor_vpipe_dev_destroy,
   .dev_query_user_va_range = panthor_kmod_dev_query_user_va_range,
   .bo_alloc = panthor_vdrm_bo_alloc,
   .bo_free = panthor_vdrm_bo_free,
   .bo_import = panthor_kmod_bo_import,
   .bo_export = panthor_vdrm_bo_export,
   .bo_mmap = panthor_vdrm_bo_mmap,
   .bo_wait = panthor_kmod_bo_wait,
   .flush_bo_map_syncs = panthor_kmod_flush_bo_map_syncs,
   .vm_create = panthor_kmod_vm_create,
   .vm_destroy = panthor_kmod_vm_destroy,
   .vm_bind = panthor_kmod_vm_bind,
   .vm_query_state = panthor_kmod_vm_query_state,
   .query_timestamp = panthor_kmod_query_timestamp,
   .bo_set_label = panthor_kmod_bo_label,
};
#endif /* HAVE_PANFROST_VDRM */
