/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 *
 * NVK Kernel Mode Driver backend for NVIDIA open-gpu-kernel-modules
 * (/dev/nvidiactl, /dev/nvidiaN, and nvidia-drm).
 */
#ifndef NVKMD_NVOPEN_H
#define NVKMD_NVOPEN_H 1

#include "nvkmd/nvkmd.h"
#include "nvkmd_nvopen_rm.h"
#include "vk_drm_syncobj.h"
#include "util/list.h"
#include "util/u_dynarray.h"
#include "util/u_math.h"
#include "util/u_memory.h"
#include "util/vma.h"

#include <sys/types.h>

#define NVKMD_NVOPEN_HEAP_START        ((uint64_t)4096)
#define NVKMD_NVOPEN_HEAP_END          ((uint64_t)(1ull << 38))
#define NVKMD_NVOPEN_REPLAY_HEAP_START NVKMD_NVOPEN_HEAP_END
#define NVKMD_NVOPEN_REPLAY_HEAP_END   ((uint64_t)(1ull << 39))
#define NVKMD_NVOPEN_INTERNAL_VA_START NVKMD_NVOPEN_REPLAY_HEAP_END
#define NVKMD_NVOPEN_INTERNAL_VA_SIZE  ((uint64_t)(1ull << 30))
#define NVKMD_NVOPEN_GSP_HOLE_START    ((uint64_t)0x100000000ull)
#define NVKMD_NVOPEN_GSP_HOLE_END      ((uint64_t)0x120000000ull)
#define NVKMD_NVOPEN_GSP_HOLE_SIZE     (NVKMD_NVOPEN_GSP_HOLE_END - NVKMD_NVOPEN_GSP_HOLE_START)
#define NVKMD_NVOPEN_RM_CTX_VA_START   ((uint64_t)(224ull << 30))
#define NVKMD_NVOPEN_RM_CTX_VA_SIZE    ((uint64_t)(2ull << 30))

#define NVKMD_NVOPEN_BIG_PAGE_B        (1ull << 16)
#define NVKMD_NVOPEN_HUGE_PAGE_B       (1ull << 21)

static inline uint64_t
nvkmd_nvopen_page_B(uint64_t size_B)
{
   if (size_B >= NVKMD_NVOPEN_HUGE_PAGE_B)
      return NVKMD_NVOPEN_HUGE_PAGE_B;
   if (size_B >= NVKMD_NVOPEN_BIG_PAGE_B)
      return NVKMD_NVOPEN_BIG_PAGE_B;
   return 1ull << 12;
}

struct nvkmd_nvopen_pdev {
   struct nvkmd_pdev base;

   struct nvopen_pdev *rpdev;
   struct nvopen_gpu_props gpu_props;

   int primary_fd;

   struct vk_sync_type syncobj_sync_type;
   const struct vk_sync_type *sync_types[2];
};

NVKMD_DECL_SUBCLASS(pdev, nvopen);

VkResult nvkmd_nvopen_try_create_pdev(struct _drmDevice *drm_device,
                                    struct vk_object_base *log_obj,
                                    enum nvk_debug debug_flags,
                                    struct nvkmd_pdev **pdev_out);

struct nvkmd_nvopen_dev {
   struct nvkmd_dev base;

   struct nvopen_dev *rdev;

   simple_mtx_t heap_mutex;
   struct util_vma_heap heap;
   struct util_vma_heap replay_heap;

   struct list_head rest_list;
   uint64_t rest_bytes;
   uint32_t rest_count;
};

NVKMD_DECL_SUBCLASS(dev, nvopen);

VkResult nvkmd_nvopen_create_dev(struct nvkmd_pdev *pdev,
                               struct vk_object_base *log_obj,
                               struct nvkmd_dev **dev_out);

struct nvkmd_nvopen_mem {
   struct nvkmd_mem base;

   struct nvopen_bo *bo;
};

NVKMD_DECL_SUBCLASS(mem, nvopen);

VkResult nvkmd_nvopen_alloc_mem(struct nvkmd_dev *dev,
                              struct vk_object_base *log_obj,
                              uint64_t size_B, uint64_t align_B,
                              enum nvkmd_mem_flags flags,
                              struct nvkmd_mem **mem_out);

VkResult nvkmd_nvopen_alloc_tiled_mem(struct nvkmd_dev *dev,
                                    struct vk_object_base *log_obj,
                                    uint64_t size_B, uint64_t align_B,
                                    uint8_t pte_kind, uint16_t tile_mode,
                                    enum nvkmd_mem_flags flags,
                                    struct nvkmd_mem **mem_out);

VkResult nvkmd_nvopen_import_dma_buf(struct nvkmd_dev *dev,
                                   struct vk_object_base *log_obj,
                                   int fd, uint64_t va_align_B,
                                   struct nvkmd_mem **mem_out);

struct nvkmd_nvopen_va {
   struct nvkmd_va base;

   uint32_t va_handle;
   bool is_sparse;
};

NVKMD_DECL_SUBCLASS(va, nvopen);

VkResult nvkmd_nvopen_alloc_va(struct nvkmd_dev *dev,
                             struct vk_object_base *log_obj,
                             enum nvkmd_va_flags flags, uint8_t pte_kind,
                             uint64_t size_B, uint64_t align_B,
                             uint64_t fixed_addr, struct nvkmd_va **va_out);
void nvkmd_nvopen_va_rest_finish(struct nvkmd_nvopen_dev *dev);

#define NVKMD_NVOPEN_MAX_SYNCS 256
#define NVKMD_NVOPEN_MAX_BINDS 4096

struct nvkmd_nvopen_exec_ctx {
   struct nvkmd_ctx base;

   struct nvopen_chan *chan;
   uint32_t max_push;

   uint32_t wait_count;
   uint32_t sig_count;
   struct nvopen_sync_op req_wait[NVKMD_NVOPEN_MAX_SYNCS];
   struct nvopen_sync_op req_sig[NVKMD_NVOPEN_MAX_SYNCS];
   struct util_dynarray req_push;
};

NVKMD_DECL_SUBCLASS(ctx, nvopen_exec);

struct nvkmd_nvopen_bind_item {
   enum nvkmd_bind_op op;
   struct nvkmd_nvopen_va *va;
   uint64_t addr;
   uint64_t range_B;
   struct nvopen_bo *bo;
   uint64_t bo_offset_B;
   uint8_t pte_kind;
};

struct nvkmd_nvopen_bind_ctx {
   struct nvkmd_ctx base;

   uint32_t wait_count;
   uint32_t sig_count;
   uint32_t op_count;
   struct nvopen_sync_op req_wait[NVKMD_NVOPEN_MAX_SYNCS];
   struct nvopen_sync_op req_sig[NVKMD_NVOPEN_MAX_SYNCS];
   struct nvkmd_nvopen_bind_item req_ops[NVKMD_NVOPEN_MAX_BINDS];
};

NVKMD_DECL_SUBCLASS(ctx, nvopen_bind);

VkResult nvkmd_nvopen_create_ctx(struct nvkmd_dev *dev,
                               struct vk_object_base *log_obj,
                               enum nvkmd_engines engines,
                               struct nvkmd_ctx **ctx_out);

#endif /* NVKMD_NVOPEN_H */
