/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */

#include "nvkmd_nvopen.h"

#include "vk_log.h"

#include <inttypes.h>

#define NVKMD_NVOPEN_REST_KEEP_B     ((uint64_t)(128ull << 20))
#define NVKMD_NVOPEN_REST_KEEP_SPANS 512u

struct nvkmd_nvopen_rest_va {
   struct list_head link;
   uint32_t va_handle;
   uint64_t addr;
   uint64_t size_B;
   bool is_replay;
   struct nvopen_chan_marks marks;
};

static VkResult
alloc_heap_addr_locked(struct nvkmd_nvopen_dev *dev,
                       struct vk_object_base *log_obj,
                       enum nvkmd_va_flags flags,
                       uint64_t size_B, uint64_t align_B,
                       uint64_t fixed_addr, uint64_t *addr_out)
{
   if (flags & NVKMD_VA_ALLOC_FIXED) {
      assert(flags & NVKMD_VA_REPLAY);
      if (fixed_addr < NVKMD_NVOPEN_REPLAY_HEAP_START ||
          fixed_addr >= NVKMD_NVOPEN_REPLAY_HEAP_END) {
         return vk_errorf(log_obj, VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS,
                          "Capture address 0x%" PRIx64 " outside replay heap",
                          fixed_addr);
      }
      if (fixed_addr & (align_B - 1)) {
         return vk_errorf(log_obj, VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS,
                          "Unaligned capture address 0x%" PRIx64, fixed_addr);
      }
      if (!util_vma_heap_alloc_addr(&dev->replay_heap, fixed_addr, size_B)) {
         return vk_errorf(log_obj, VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS,
                          "Replay address collision 0x%" PRIx64, fixed_addr);
      }
      *addr_out = fixed_addr;
   } else if (flags & NVKMD_VA_REPLAY) {
      *addr_out = util_vma_heap_alloc(&dev->replay_heap, size_B, align_B);
      if (*addr_out == 0)
         return vk_error(log_obj, VK_ERROR_OUT_OF_DEVICE_MEMORY);
   } else {
      *addr_out = util_vma_heap_alloc(&dev->heap, size_B, align_B);
      if (*addr_out == 0)
         return vk_error(log_obj, VK_ERROR_OUT_OF_DEVICE_MEMORY);
   }
   return VK_SUCCESS;
}

static void
reap_rest_vas(struct nvkmd_nvopen_dev *dev,
              uint64_t keep_B,
              uint32_t keep_spans,
              bool force_early)
{
   struct list_head to_free;
   list_inithead(&to_free);

   simple_mtx_lock(&dev->heap_mutex);
   list_for_each_entry_safe(struct nvkmd_nvopen_rest_va, node, &dev->rest_list, link) {
      if (dev->rest_bytes <= keep_B && dev->rest_count <= keep_spans)
         break;

      if (!nvopen_dev_chan_marks_passed(dev->rdev, &node->marks) && !force_early)
         break;

      list_del(&node->link);
      list_addtail(&node->link, &to_free);
      dev->rest_bytes -= node->size_B;
      dev->rest_count--;
   }
   simple_mtx_unlock(&dev->heap_mutex);

   if (list_is_empty(&to_free))
      return;

   list_for_each_entry(struct nvkmd_nvopen_rest_va, node, &to_free, link)
      nvopen_va_free(dev->rdev, node->va_handle);

   simple_mtx_lock(&dev->heap_mutex);
   list_for_each_entry_safe(struct nvkmd_nvopen_rest_va, node, &to_free, link) {
      list_del(&node->link);
      if (node->is_replay)
         util_vma_heap_free(&dev->replay_heap, node->addr, node->size_B);
      else
         util_vma_heap_free(&dev->heap, node->addr, node->size_B);
      FREE(node);
   }
   simple_mtx_unlock(&dev->heap_mutex);
}

static void
retire_va_to_rest(struct nvkmd_nvopen_dev *dev,
                  uint32_t va_handle,
                  uint64_t addr,
                  uint64_t size_B,
                  bool is_replay,
                  bool is_sparse)
{
   /*
    * Unbind mapped BOs immediately: on sparse VAs RM's gvaspaceUnmap calls
    * mmuWalkSparsify, turning PTEs into hardware sparse-zero PTEs so any
    * in-flight GPU shader/descriptor read returns 0 instead of raising Xid 31,
    * while releasing RM mapping references on the underlying BOs right away.
    */
   if (is_sparse)
      (void)nvopen_va_unbind(dev->rdev, va_handle, addr, size_B);

   struct nvkmd_nvopen_rest_va *node = CALLOC_STRUCT(nvkmd_nvopen_rest_va);
   if (!node) {
      nvopen_va_free(dev->rdev, va_handle);
      simple_mtx_lock(&dev->heap_mutex);
      if (is_replay)
         util_vma_heap_free(&dev->replay_heap, addr, size_B);
      else
         util_vma_heap_free(&dev->heap, addr, size_B);
      simple_mtx_unlock(&dev->heap_mutex);
      return;
   }

   node->va_handle = va_handle;
   node->addr = addr;
   node->size_B = size_B;
   node->is_replay = is_replay;
   nvopen_dev_snapshot_chan_marks(dev->rdev, &node->marks);

   simple_mtx_lock(&dev->heap_mutex);
   list_addtail(&node->link, &dev->rest_list);
   dev->rest_bytes += size_B;
   dev->rest_count++;
   bool need_reap = (dev->rest_bytes > NVKMD_NVOPEN_REST_KEEP_B ||
                     dev->rest_count > NVKMD_NVOPEN_REST_KEEP_SPANS);
   simple_mtx_unlock(&dev->heap_mutex);

   if (need_reap)
      reap_rest_vas(dev, NVKMD_NVOPEN_REST_KEEP_B, NVKMD_NVOPEN_REST_KEEP_SPANS, false);
}

void
nvkmd_nvopen_va_rest_finish(struct nvkmd_nvopen_dev *dev)
{
   reap_rest_vas(dev, 0, 0, true /* force_early */);
}

VkResult
nvkmd_nvopen_alloc_va(struct nvkmd_dev *_dev,
                    struct vk_object_base *log_obj,
                    enum nvkmd_va_flags flags, uint8_t pte_kind,
                    uint64_t size_B, uint64_t align_B,
                    uint64_t fixed_addr, struct nvkmd_va **va_out)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_dev);

   struct nvkmd_nvopen_va *va = CALLOC_STRUCT(nvkmd_nvopen_va);
   if (!va)
      return vk_error(log_obj, VK_ERROR_OUT_OF_HOST_MEMORY);

   const uint32_t min_align_B = _dev->pdev->bind_align_B;
   assert(util_is_power_of_two_or_zero64(align_B));
   align_B = MAX2(align_B, min_align_B);
   size_B = align64(size_B, align_B);

   uint64_t heap_align_B = align_B;
   if (!(flags & NVKMD_VA_ALLOC_FIXED) && (size_B & 0xffffULL) == 0) {
      heap_align_B = MAX2(heap_align_B,
                          size_B >= (2ULL << 20) ? (2ULL << 20) : 65536ULL);
   }

   assert((fixed_addr == 0) == !(flags & NVKMD_VA_ALLOC_FIXED));

   simple_mtx_lock(&dev->heap_mutex);
   VkResult result = alloc_heap_addr_locked(dev, log_obj, flags, size_B,
                                            heap_align_B, fixed_addr,
                                            &va->base.addr);
   bool has_resting = (result != VK_SUCCESS && dev->rest_count > 0);
   simple_mtx_unlock(&dev->heap_mutex);

   if (has_resting) {
      reap_rest_vas(dev, 0, 0, false);
      simple_mtx_lock(&dev->heap_mutex);
      result = alloc_heap_addr_locked(dev, log_obj, flags, size_B,
                                      heap_align_B, fixed_addr,
                                      &va->base.addr);
      has_resting = (result != VK_SUCCESS && dev->rest_count > 0);
      simple_mtx_unlock(&dev->heap_mutex);
      if (has_resting) {
         reap_rest_vas(dev, 0, 0, true);
         simple_mtx_lock(&dev->heap_mutex);
         result = alloc_heap_addr_locked(dev, log_obj, flags, size_B,
                                         heap_align_B, fixed_addr,
                                         &va->base.addr);
         simple_mtx_unlock(&dev->heap_mutex);
      }
   }

   if (result != VK_SUCCESS) {
      FREE(va);
      return result;
   }

   bool is_sparse = true;
   uint64_t rm_addr = va->base.addr;
   int err = nvopen_va_alloc(dev->rdev, va->base.addr, size_B, align_B,
                           true /* fixed */, true /* sparse */,
                           &va->va_handle, &rm_addr);
   if (err != 0 && !(flags & NVKMD_VA_SPARSE)) {
      is_sparse = false;
      rm_addr = va->base.addr;
      err = nvopen_va_alloc(dev->rdev, va->base.addr, size_B, align_B,
                          true /* fixed */, false /* sparse */,
                          &va->va_handle, &rm_addr);
   }
   if (err != 0 || rm_addr != va->base.addr) {
      const uint64_t failed_addr = va->base.addr;
      if (va->va_handle)
         nvopen_va_free(dev->rdev, va->va_handle);
      simple_mtx_lock(&dev->heap_mutex);
      if (flags & NVKMD_VA_REPLAY)
         util_vma_heap_free(&dev->replay_heap, failed_addr, size_B);
      else
         util_vma_heap_free(&dev->heap, failed_addr, size_B);
      simple_mtx_unlock(&dev->heap_mutex);
      FREE(va);
      return vk_errorf(log_obj, VK_ERROR_OUT_OF_DEVICE_MEMORY,
                       "nvopen_va_alloc(addr=0x%" PRIx64 ", size=0x%" PRIx64 ", flags=0x%x) failed (%d)",
                       failed_addr, size_B, flags, err);
   }

   va->base.ops = &nvkmd_nvopen_va_ops;
   va->base.dev = &dev->base;
   va->base.flags = flags;
   va->base.pte_kind = pte_kind;
   va->base.size_B = size_B;
   va->is_sparse = is_sparse;

   *va_out = &va->base;
   return VK_SUCCESS;
}

static void
nvkmd_nvopen_va_free(struct nvkmd_va *_va)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_va->dev);
   struct nvkmd_nvopen_va *va = nvkmd_nvopen_va(_va);
   const bool is_replay = (va->base.flags & NVKMD_VA_REPLAY) != 0;
   const bool is_sparse = va->is_sparse;
   const uint64_t addr = va->base.addr;
   const uint64_t size_B = va->base.size_B;
   const uint32_t va_handle = va->va_handle;

   FREE(va);
   retire_va_to_rest(dev, va_handle, addr, size_B, is_replay, is_sparse);
}

static VkResult
nvkmd_nvopen_va_bind_mem(struct nvkmd_va *_va,
                       struct vk_object_base *log_obj,
                       uint64_t va_offset_B,
                       struct nvkmd_mem *_mem,
                       uint64_t mem_offset_B,
                       uint64_t range_B)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_va->dev);
   struct nvkmd_nvopen_va *va = nvkmd_nvopen_va(_va);
   struct nvkmd_nvopen_mem *mem = nvkmd_nvopen_mem(_mem);

   assert(_mem->dev == _va->dev);

   int err = nvopen_va_bind(dev->rdev, va->va_handle,
                          va->base.addr + va_offset_B,
                          mem->bo, mem_offset_B, range_B,
                          va->base.pte_kind);
   if (err != 0)
      return vk_errorf(log_obj, VK_ERROR_OUT_OF_DEVICE_MEMORY,
                       "nvopen_va_bind failed (%d)", err);
   return VK_SUCCESS;
}

static VkResult
nvkmd_nvopen_va_unbind(struct nvkmd_va *_va,
                     struct vk_object_base *log_obj,
                     uint64_t va_offset_B,
                     uint64_t range_B)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_va->dev);
   struct nvkmd_nvopen_va *va = nvkmd_nvopen_va(_va);

   int err = nvopen_va_unbind(dev->rdev, va->va_handle,
                            va->base.addr + va_offset_B, range_B);
   if (err != 0)
      return vk_errorf(log_obj, VK_ERROR_UNKNOWN,
                       "nvopen_va_unbind failed (%d)", err);
   return VK_SUCCESS;
}

const struct nvkmd_va_ops nvkmd_nvopen_va_ops = {
   .free = nvkmd_nvopen_va_free,
   .bind_mem = nvkmd_nvopen_va_bind_mem,
   .unbind = nvkmd_nvopen_va_unbind,
};
