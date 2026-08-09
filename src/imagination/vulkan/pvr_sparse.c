/*
 * Copyright © 2026 Gyeyoung Baek <gye976@gmail.com>
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <vulkan/vulkan.h>

#include "pvr_buffer.h"
#include "pvr_device.h"
#include "pvr_sparse.h"
#include "util/u_math.h"
#include "vk_alloc.h"
#include "vk_log.h"
#include "vk_queue.h"
#include "vk_sync.h"
#include "vk_util.h"

typedef vk_outarray(struct pvr_winsys_vm_bind_op) pvr_vm_bind_op_array;

static void pvr_sparse_fill_op(struct pvr_device *device,
                               struct pvr_winsys_vm_bind_op *op,
                               pvr_dev_addr_t resource_addr,
                               const VkSparseMemoryBind *bind)
{
   *op = (struct pvr_winsys_vm_bind_op){
      .dev_addr = PVR_DEV_ADDR_OFFSET(resource_addr, bind->resourceOffset),
      .size = align64(bind->size, device->ws->page_size),
   };

   if (bind->memory == VK_NULL_HANDLE) {
      op->type = PVR_WINSYS_VM_BIND_OP_UNMAP;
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
   vk_outarray_append_typed (struct pvr_winsys_vm_bind_op, out, op)
      pvr_sparse_fill_op(device, op, buffer->dev_addr, bind);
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
}

VkResult pvr_sparse_queue_bind(struct vk_queue *vk_queue,
                               struct vk_queue_submit *submit)
{
   struct pvr_device *device = vk_to_pvr_device(vk_queue->base.device);
   struct pvr_winsys_vm_bind_op *ops = NULL;
   pvr_vm_bind_op_array out;
   uint32_t op_count = 0;
   VkResult result;

   assert(!submit->image_opaque_bind_count);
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
