/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */

#include "nvkmd_nvopen.h"

#include "vk_log.h"

VkResult
nvkmd_nvopen_create_dev(struct nvkmd_pdev *_pdev,
                      struct vk_object_base *log_obj,
                      struct nvkmd_dev **dev_out)
{
   struct nvkmd_nvopen_pdev *pdev = nvkmd_nvopen_pdev(_pdev);

   struct nvkmd_nvopen_dev *dev = CALLOC_STRUCT(nvkmd_nvopen_dev);
   if (!dev)
      return vk_error(log_obj, VK_ERROR_OUT_OF_HOST_MEMORY);

   int err = nvopen_dev_create(pdev->rpdev,
                             NVKMD_NVOPEN_INTERNAL_VA_START,
                             NVKMD_NVOPEN_INTERNAL_VA_SIZE,
                             &dev->rdev);
   if (err != 0) {
      FREE(dev);
      return vk_errorf(log_obj, VK_ERROR_INITIALIZATION_FAILED,
                       "Failed to create NVIDIA RM device: %d", err);
   }

   dev->base.ops = &nvkmd_nvopen_dev_ops;
   dev->base.pdev = &pdev->base;
   dev->base.va_start = 0;
   dev->base.va_end = NVKMD_NVOPEN_REPLAY_HEAP_END;

   list_inithead(&dev->base.mems);
   list_inithead(&dev->rest_list);
   simple_mtx_init(&dev->base.mems_mutex, mtx_plain);
   simple_mtx_init(&dev->heap_mutex, mtx_plain);

   util_vma_heap_init(&dev->heap, NVKMD_NVOPEN_HEAP_START,
                      NVKMD_NVOPEN_HEAP_END - NVKMD_NVOPEN_HEAP_START);
   /* Carve out GSP-RM's SPLIT_VAS_SERVER_RM_MANAGED_VA [4 GiB, 4.5 GiB) window */
   util_vma_heap_alloc_addr(&dev->heap, NVKMD_NVOPEN_GSP_HOLE_START,
                            NVKMD_NVOPEN_GSP_HOLE_SIZE);
   /* Carve out [224 GiB, 226 GiB) for Client RM's internal TSG/GR/CILP context buffers */
   util_vma_heap_alloc_addr(&dev->heap, NVKMD_NVOPEN_RM_CTX_VA_START,
                            NVKMD_NVOPEN_RM_CTX_VA_SIZE);

   util_vma_heap_init(&dev->replay_heap, NVKMD_NVOPEN_REPLAY_HEAP_START,
                      NVKMD_NVOPEN_REPLAY_HEAP_END - NVKMD_NVOPEN_REPLAY_HEAP_START);

   *dev_out = &dev->base;
   return VK_SUCCESS;
}

static void
nvkmd_nvopen_dev_destroy(struct nvkmd_dev *_dev)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_dev);

   nvkmd_nvopen_va_rest_finish(dev);

   util_vma_heap_finish(&dev->heap);
   util_vma_heap_finish(&dev->replay_heap);

   simple_mtx_destroy(&dev->heap_mutex);
   simple_mtx_destroy(&dev->base.mems_mutex);

   nvopen_dev_destroy(dev->rdev);
   FREE(dev);
}

static uint64_t
nvkmd_nvopen_dev_get_gpu_timestamp(struct nvkmd_dev *_dev)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_dev);
   return nvopen_dev_get_timestamp(dev->rdev);
}

static int
nvkmd_nvopen_dev_get_drm_fd(struct nvkmd_dev *_dev)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_dev);
   return nvopen_dev_drm_fd(dev->rdev);
}

const struct nvkmd_dev_ops nvkmd_nvopen_dev_ops = {
   .destroy = nvkmd_nvopen_dev_destroy,
   .get_gpu_timestamp = nvkmd_nvopen_dev_get_gpu_timestamp,
   .get_drm_fd = nvkmd_nvopen_dev_get_drm_fd,
   .alloc_mem = nvkmd_nvopen_alloc_mem,
   .alloc_tiled_mem = nvkmd_nvopen_alloc_tiled_mem,
   .import_dma_buf = nvkmd_nvopen_import_dma_buf,
   .alloc_va = nvkmd_nvopen_alloc_va,
   .create_ctx = nvkmd_nvopen_create_ctx,
};
