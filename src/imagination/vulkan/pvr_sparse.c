/*
 * Copyright © 2026 Gyeyoung Baek <gye976@gmail.com>
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <vulkan/vulkan.h>

#include "pvr_buffer.h"
#include "pvr_device.h"
#include "pvr_image.h"
#include "pvr_physical_device.h"
#include "pvr_sparse.h"
#include "util/log.h"
#include "util/u_math.h"
#include "vk_alloc.h"
#include "vk_enum_to_str.h"
#include "vk_format.h"
#include "vk_log.h"
#include "vk_queue.h"
#include "vk_sync.h"
#include "vk_util.h"

/* A synchronous VM_BIND is not ordered against queued ones, so queue this one
 * too and wait for it. A failed queued request makes the VM context unusable:
 * the failure is reported by later calls on it, not necessarily by this wait.
 */
static VkResult
pvr_sparse_bind_and_wait(struct pvr_device *device,
                         const struct pvr_winsys_vm_bind_op *ops,
                         uint32_t op_count)
{
   struct vk_sync *sync;
   VkResult result;

   result =
      vk_sync_create(&device->vk, &device->ws->syncobj_type, 0U, 0UL, &sync);
   if (result != VK_SUCCESS)
      return result;

   const struct vk_sync_signal signal = { .sync = sync };
   const struct pvr_winsys_vm_bind bind = {
      .ops = ops,
      .op_count = op_count,
      .signals = &signal,
      .signal_count = 1,
   };

   result = device->ws->ops->vm_bind(device->ws, &bind);
   if (result == VK_SUCCESS)
      result =
         vk_sync_wait(&device->vk, sync, 0U, VK_SYNC_WAIT_COMPLETE, UINT64_MAX);

   vk_sync_destroy(&device->vk, sync);

   return result;
}

static VkResult pvr_sparse_map_range(struct pvr_device *device,
                                     pvr_dev_addr_t dev_addr,
                                     uint64_t size)
{
   const struct pvr_winsys_vm_bind_op op = {
      .type = PVR_WINSYS_VM_BIND_OP_MAP_SPARSE,
      .dev_addr = dev_addr,
      .size = size,
   };

   return pvr_sparse_bind_and_wait(device, &op, 1);
}

static VkResult pvr_sparse_unmap_range(struct pvr_device *device,
                                       pvr_dev_addr_t dev_addr,
                                       uint64_t size)
{
   const struct pvr_winsys_vm_bind_op op = {
      .type = PVR_WINSYS_VM_BIND_OP_UNMAP,
      .dev_addr = dev_addr,
      .size = size,
   };

   return pvr_sparse_bind_and_wait(device, &op, 1);
}

VkResult pvr_sparse_vma_reserve(struct pvr_device *device,
                                VkDeviceSize size,
                                VkDeviceSize alignment,
                                bool residency,
                                struct pvr_winsys_vma **const vma_out,
                                pvr_dev_addr_t *const dev_addr_out)
{
   struct pvr_winsys_vma *vma;
   VkResult result;

   result = device->ws->ops->heap_alloc(device->heaps.general_heap,
                                        size,
                                        alignment,
                                        &vma);
   if (result != VK_SUCCESS)
      return result;

   if (residency) {
      result = pvr_sparse_map_range(device, vma->dev_addr, vma->size);
      if (result != VK_SUCCESS) {
         pvr_sparse_vma_free(device, vma);
         return result;
      }
   }

   *vma_out = vma;
   *dev_addr_out = vma->dev_addr;

   return VK_SUCCESS;
}

void pvr_sparse_vma_free(struct pvr_device *device, struct pvr_winsys_vma *vma)
{
   VkResult result;

   if (!vma)
      return;

   result = pvr_sparse_unmap_range(device, vma->dev_addr, vma->size);
   if (result != VK_SUCCESS) {
      mesa_loge("Failed to unmap a sparse resource's address range (%s); "
                "leaking the range.",
                vk_Result_to_str(result));
      return;
   }

   device->ws->ops->heap_free(vma);
}

bool pvr_sparse_image_format_supported(
   const struct pvr_physical_device *pdevice,
   const VkPhysicalDeviceImageFormatInfo2 *info)
{
   const struct vk_features *features = &pdevice->vk.supported_features;
   const VkPhysicalDeviceExternalImageFormatInfo *external_info =
      vk_find_struct_const(info->pNext,
                           PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO);

   if (!features->sparseBinding)
      return false;

   /* TODO: Only residency needs this. Linear binding is untested. */
   if (info->tiling != VK_IMAGE_TILING_OPTIMAL)
      return false;

   /* TODO: Multi-planar is untested. Residency also needs per-plane reqs. */
   if (vk_format_get_plane_count(info->format) > 1)
      return false;

   /* TODO: External memory with sparse is untested. */
   if (external_info && external_info->handleType)
      return false;

   if ((info->flags & VK_IMAGE_CREATE_SPARSE_ALIASED_BIT) &&
       !features->sparseResidencyAliased) {
      return false;
   }

   if (info->flags & VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT)
      return false;

   return true;
}

typedef vk_outarray(struct pvr_winsys_vm_bind_op) pvr_vm_bind_op_array;

static void pvr_sparse_fill_op(struct pvr_device *device,
                               struct pvr_winsys_vm_bind_op *op,
                               pvr_dev_addr_t resource_addr,
                               bool residency,
                               const VkSparseMemoryBind *bind)
{
   *op = (struct pvr_winsys_vm_bind_op){
      .dev_addr = PVR_DEV_ADDR_OFFSET(resource_addr, bind->resourceOffset),
      .size = align64(bind->size, device->ws->page_size),
   };

   if (bind->memory == VK_NULL_HANDLE) {
      op->type = residency ? PVR_WINSYS_VM_BIND_OP_MAP_SPARSE
                           : PVR_WINSYS_VM_BIND_OP_UNMAP;
      return;
   }

   VK_FROM_HANDLE(pvr_device_memory, mem, bind->memory);

   op->type = PVR_WINSYS_VM_BIND_OP_MAP;
   op->bo = mem->bo;
   op->bo_offset = bind->memoryOffset;
}

static void pvr_sparse_fill_buffer_ops(struct pvr_device *device,
                                       pvr_vm_bind_op_array *out,
                                       const struct pvr_buffer *buffer,
                                       const VkSparseMemoryBind *bind)
{
   const bool residency =
      buffer->vk.create_flags & VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT;

   vk_outarray_append_typed (struct pvr_winsys_vm_bind_op, out, op)
      pvr_sparse_fill_op(device, op, buffer->dev_addr, residency, bind);
}

static void pvr_sparse_fill_image_opaque_ops(struct pvr_device *device,
                                             pvr_vm_bind_op_array *out,
                                             const struct pvr_image *image,
                                             const VkSparseMemoryBind *bind)
{
   vk_outarray_append_typed (struct pvr_winsys_vm_bind_op, out, op)
      pvr_sparse_fill_op(device, op, image->dev_addr, false, bind);
}

static void pvr_sparse_fill_vm_bind_ops(struct pvr_device *device,
                                        const struct vk_queue_submit *submit,
                                        pvr_vm_bind_op_array *out)
{
   for (uint32_t i = 0; i < submit->buffer_bind_count; i++) {
      const VkSparseBufferMemoryBindInfo *info = &submit->buffer_binds[i];
      VK_FROM_HANDLE(pvr_buffer, buffer, info->buffer);

      for (uint32_t j = 0; j < info->bindCount; j++)
         pvr_sparse_fill_buffer_ops(device, out, buffer, &info->pBinds[j]);
   }

   for (uint32_t i = 0; i < submit->image_opaque_bind_count; i++) {
      const VkSparseImageOpaqueMemoryBindInfo *info =
         &submit->image_opaque_binds[i];
      VK_FROM_HANDLE(pvr_image, image, info->image);

      for (uint32_t j = 0; j < info->bindCount; j++)
         pvr_sparse_fill_image_opaque_ops(device, out, image, &info->pBinds[j]);
   }
}

VkResult pvr_sparse_queue_bind(struct vk_queue *vk_queue,
                               struct vk_queue_submit *submit)
{
   struct pvr_device *device = vk_to_pvr_device(vk_queue->base.device);
   struct pvr_winsys_vm_bind_op *ops = NULL;
   pvr_vm_bind_op_array out;
   uint32_t op_count = 0;
   VkResult result;

   assert(!submit->image_bind_count);

   /* First pass counts, second pass fills. */
   vk_outarray_init(&out, NULL, &op_count);
   pvr_sparse_fill_vm_bind_ops(device, submit, &out);

   if (op_count) {
      const uint32_t alloc_count = op_count;

      ops = vk_alloc(&device->vk.alloc,
                     sizeof(*ops) * alloc_count,
                     8,
                     VK_SYSTEM_ALLOCATION_SCOPE_COMMAND);
      if (!ops)
         return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

      vk_outarray_init(&out, ops, &op_count);
      pvr_sparse_fill_vm_bind_ops(device, submit, &out);
      assert(vk_outarray_status(&out) == VK_SUCCESS);
      assert(op_count == alloc_count);
   }

   /* vm_bind must be called even with no ops, as the submit may only
    * carry waits and signals.
    */
   const struct pvr_winsys_vm_bind bind = {
      .ops = ops,
      .op_count = op_count,
      .waits = submit->waits,
      .wait_count = submit->wait_count,
      .signals = submit->signals,
      .signal_count = submit->signal_count,
   };

   result = device->ws->ops->vm_bind(device->ws, &bind);

   vk_free(&device->vk.alloc, ops);

   return result;
}
