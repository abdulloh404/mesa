/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */

#include "nvkmd_nvopen.h"

#include "vk_log.h"

#include <sys/mman.h>

static VkResult
create_mem_or_unref_bo(struct nvkmd_nvopen_dev *dev,
                       struct vk_object_base *log_obj,
                       enum nvkmd_mem_flags mem_flags,
                       struct nvopen_bo *bo,
                       enum nvkmd_va_flags va_flags,
                       uint64_t va_align_B,
                       struct nvkmd_mem **mem_out)
{
   const struct nvopen_bo_info *binfo = nvopen_bo_get_info(bo);
   const uint64_t size_B = binfo->size_B;
   VkResult result;

   struct nvkmd_nvopen_mem *mem = CALLOC_STRUCT(nvkmd_nvopen_mem);
   if (!mem) {
      nvopen_bo_unref(bo);
      return vk_error(log_obj, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   va_align_B = MAX2(dev->base.pdev->bind_align_B, va_align_B);
   nvkmd_mem_init(&dev->base, &mem->base, &nvkmd_nvopen_mem_ops,
                  mem_flags, size_B, dev->base.pdev->bind_align_B);
   mem->bo = bo;

   result = nvkmd_dev_alloc_va(&dev->base, log_obj,
                               va_flags, binfo->pte_kind,
                               size_B, va_align_B,
                               0 /* fixed_addr */,
                               &mem->base.va);
   if (result != VK_SUCCESS)
      goto fail_mem;

   result = nvkmd_va_bind_mem(mem->base.va, log_obj, 0 /* va_offset_B */,
                              &mem->base, 0 /* mem_offset_B */, size_B);
   if (result != VK_SUCCESS)
      goto fail_va;

   *mem_out = &mem->base;
   return VK_SUCCESS;

fail_va:
   nvkmd_va_free(mem->base.va);
fail_mem:
   FREE(mem);
   nvopen_bo_unref(bo);
   return result;
}

VkResult
nvkmd_nvopen_alloc_mem(struct nvkmd_dev *dev,
                     struct vk_object_base *log_obj,
                     uint64_t size_B, uint64_t align_B,
                     enum nvkmd_mem_flags flags,
                     struct nvkmd_mem **mem_out)
{
   return nvkmd_nvopen_alloc_tiled_mem(dev, log_obj, size_B, align_B,
                                     0 /* pte_kind */, 0 /* tile_mode */,
                                     flags, mem_out);
}

VkResult
nvkmd_nvopen_alloc_tiled_mem(struct nvkmd_dev *_dev,
                           struct vk_object_base *log_obj,
                           uint64_t size_B, uint64_t align_B,
                           uint8_t pte_kind, uint16_t tile_mode,
                           enum nvkmd_mem_flags flags,
                           struct nvkmd_mem **mem_out)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_dev);
   struct nvkmd_nvopen_pdev *pdev = nvkmd_nvopen_pdev(dev->base.pdev);

   assert(util_bitcount(flags & (NVKMD_MEM_LOCAL |
                                 NVKMD_MEM_GART |
                                 NVKMD_MEM_VRAM)) == 1);

   bool want_vram = false;
   bool allow_gart_fallback = false;
   if (pdev->base.debug_flags & NVK_DEBUG_FORCE_GART) {
      want_vram = false;
   } else if (flags & NVKMD_MEM_VRAM) {
      want_vram = true;
   } else if (flags & NVKMD_MEM_LOCAL) {
      want_vram = pdev->base.dev_info.vram_size_B > 0;
      allow_gart_fallback = true;
   }

   assert(util_is_power_of_two_or_zero64(align_B));
   const uint64_t orig_align_B = MAX2(align_B, dev->base.pdev->bind_align_B);
   const uint64_t orig_size_B = align64(size_B, orig_align_B);
   align_B = orig_align_B;
   size_B = orig_size_B;

   if (want_vram &&
       !(flags & NVKMD_MEM_SHARED) &&
       (!(flags & NVKMD_MEM_CAN_MAP) ||
        pdev->base.dev_info.bar_size_B >= pdev->base.dev_info.vram_size_B)) {
      uint64_t page_B = nvkmd_nvopen_page_B(size_B);
      uint64_t large_B = align64(size_B, page_B);
      if (page_B == NVKMD_NVOPEN_HUGE_PAGE_B && large_B - size_B > size_B / 8) {
         page_B = NVKMD_NVOPEN_BIG_PAGE_B;
         large_B = align64(size_B, page_B);
      }
      if (page_B >= NVKMD_NVOPEN_BIG_PAGE_B && large_B - size_B <= size_B / 8) {
         bool fits = (flags & NVKMD_MEM_VRAM) != 0;
         if (!fits) {
            const uint64_t vram_B = pdev->base.dev_info.vram_size_B;
            const uint64_t used_B = nvopen_pdev_get_vram_used(pdev->rpdev);
            fits = used_B && (used_B + large_B + vram_B / 32 <= vram_B);
         }
         if (fits) {
            size_B = large_B;
            align_B = MAX2(align_B, page_B);
         }
      }
   }

   flags |= NVKMD_MEM_COHERENT;

   const bool allow_compr = want_vram &&
                            !(flags & (NVKMD_MEM_CAN_MAP | NVKMD_MEM_SHARED)) &&
                            !(pdev->base.debug_flags & NVK_DEBUG_NO_COMPRESSION);

   struct nvopen_bo *bo = NULL;
   int err = nvopen_bo_alloc(dev->rdev, size_B, align_B,
                           want_vram, allow_gart_fallback,
                           true /* coherent */, allow_compr,
                           pte_kind, tile_mode, &bo);
   if ((err != 0 || !bo) && size_B != orig_size_B) {
      size_B = orig_size_B;
      align_B = orig_align_B;
      err = nvopen_bo_alloc(dev->rdev, size_B, align_B,
                          want_vram, allow_gart_fallback,
                          true /* coherent */, allow_compr,
                          pte_kind, tile_mode, &bo);
   }
   if (err != 0 || !bo)
      return vk_errorf(log_obj, VK_ERROR_OUT_OF_DEVICE_MEMORY,
                       "nvopen_bo_alloc failed (%d)", err);

   const struct nvopen_bo_info *binfo = nvopen_bo_get_info(bo);
   enum nvkmd_va_flags va_flags = binfo->is_vidmem ? 0 : NVKMD_VA_GART;
   return create_mem_or_unref_bo(dev, log_obj, flags, bo, va_flags,
                                 MAX2(orig_align_B, nvkmd_nvopen_page_B(binfo->size_B)),
                                 mem_out);
}

VkResult
nvkmd_nvopen_import_dma_buf(struct nvkmd_dev *_dev,
                          struct vk_object_base *log_obj,
                          int fd, uint64_t va_align_B,
                          struct nvkmd_mem **mem_out)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_dev);

   struct nvopen_bo *bo = NULL;
   int err = nvopen_bo_import_dma_buf(dev->rdev, fd, &bo);
   if (err != 0 || !bo)
      return vk_errorf(log_obj, VK_ERROR_INVALID_EXTERNAL_HANDLE,
                       "nvopen_bo_import_dma_buf failed (%d)", err);

   enum nvkmd_mem_flags flags =
      NVKMD_MEM_SHARED | NVKMD_MEM_LOCAL | NVKMD_MEM_CAN_MAP | NVKMD_MEM_COHERENT;

   va_align_B = MAX2(va_align_B, nvkmd_nvopen_page_B(nvopen_bo_get_info(bo)->size_B));
   return create_mem_or_unref_bo(dev, log_obj, flags, bo, 0 /* va_flags */,
                                 va_align_B, mem_out);
}

static void
nvkmd_nvopen_mem_free(struct nvkmd_mem *_mem)
{
   struct nvkmd_nvopen_mem *mem = nvkmd_nvopen_mem(_mem);

   if (mem->base.va)
      nvkmd_va_free(mem->base.va);
   nvopen_bo_unref(mem->bo);
   FREE(mem);
}

static VkResult
nvkmd_nvopen_mem_map(struct nvkmd_mem *_mem,
                   struct vk_object_base *log_obj,
                   enum nvkmd_mem_map_flags map_flags,
                   void *fixed_addr,
                   void **map_out)
{
   struct nvkmd_nvopen_mem *mem = nvkmd_nvopen_mem(_mem);

   int prot = 0;
   if (map_flags & NVKMD_MEM_MAP_RD)
      prot |= PROT_READ;
   if (map_flags & NVKMD_MEM_MAP_WR)
      prot |= PROT_WRITE;

   void *target = (map_flags & NVKMD_MEM_MAP_FIXED) ? fixed_addr : NULL;
   void *map = nvopen_bo_map(mem->bo, prot, target);
   if (!map)
      return vk_error(log_obj, VK_ERROR_MEMORY_MAP_FAILED);

   *map_out = map;
   return VK_SUCCESS;
}

static void
nvkmd_nvopen_mem_unmap(struct nvkmd_mem *_mem,
                     enum nvkmd_mem_map_flags flags,
                     void *map)
{
   struct nvkmd_nvopen_mem *mem = nvkmd_nvopen_mem(_mem);
   munmap(map, mem->base.size_B);
}

static VkResult
nvkmd_nvopen_mem_overmap(struct nvkmd_mem *_mem,
                       struct vk_object_base *log_obj,
                       enum nvkmd_mem_map_flags flags,
                       void *map)
{
   struct nvkmd_nvopen_mem *mem = nvkmd_nvopen_mem(_mem);

   void *new_map = mmap(map, mem->base.size_B, PROT_NONE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
   if (new_map == MAP_FAILED)
      return vk_errorf(log_obj, VK_ERROR_MEMORY_MAP_FAILED,
                       "Failed to map over original mapping");

   assert(new_map == map);
   return VK_SUCCESS;
}

static VkResult
nvkmd_nvopen_mem_export_dma_buf(struct nvkmd_mem *_mem,
                              struct vk_object_base *log_obj,
                              int *fd_out)
{
   struct nvkmd_nvopen_mem *mem = nvkmd_nvopen_mem(_mem);
   int err = nvopen_bo_export_dma_buf(mem->bo, fd_out);
   if (err != 0)
      return vk_errorf(log_obj, VK_ERROR_TOO_MANY_OBJECTS,
                       "Failed to export dma-buf (%d)", err);
   return VK_SUCCESS;
}

static uint32_t
nvkmd_nvopen_mem_log_handle(struct nvkmd_mem *_mem)
{
   return nvopen_bo_log_handle(nvkmd_nvopen_mem(_mem)->bo);
}

const struct nvkmd_mem_ops nvkmd_nvopen_mem_ops = {
   .free = nvkmd_nvopen_mem_free,
   .map = nvkmd_nvopen_mem_map,
   .unmap = nvkmd_nvopen_mem_unmap,
   .overmap = nvkmd_nvopen_mem_overmap,
   .export_dma_buf = nvkmd_nvopen_mem_export_dma_buf,
   .log_handle = nvkmd_nvopen_mem_log_handle,
};
