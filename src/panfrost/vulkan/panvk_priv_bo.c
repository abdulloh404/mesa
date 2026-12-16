/*
 * Copyright © 2021 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>

#include "vk_alloc.h"
#include "vk_log.h"

#include "panvk_device.h"
#include "panvk_priv_bo.h"

#include "kmod/pan_kmod.h"
#include "pan_props.h"

#include "genxml/decode.h"

static VkResult
bo_normal_bind(struct panvk_priv_bo *priv_bo)
{
   struct panvk_device *dev = priv_bo->dev;
   struct pan_kmod_bo *bo = priv_bo->bo;
   uint32_t flags = priv_bo->flags;
   struct pan_kmod_vm_op op = {
      .type = PAN_KMOD_VM_OP_TYPE_MAP,
      .va = {
         .start = PAN_KMOD_VM_MAP_AUTO_VA,
         .size = pan_kmod_bo_size(bo),
      },
      .map = {
         .bo = priv_bo->bo,
         .bo_offset = 0,
      },
   };
   VkResult result;
   int ret;

   if (!(dev->kmod.vm->flags & PAN_KMOD_VM_FLAG_AUTO_VA)) {
      enum panvk_va_heap_id heap = flags & PAN_KMOD_BO_FLAG_EXECUTABLE
                                      ? PANVK_EXEC_VA_HEAP
                                      : PANVK_NO_EXEC_VA_HEAP;
      op.va.start =
         panvk_as_alloc(dev, heap, op.va.size,
                        pan_choose_gpu_va_alignment(dev->kmod.vm, op.va.size));
      if (!op.va.start)
         return panvk_error(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY);
   }

   ret = pan_kmod_vm_bind(dev->kmod.vm, PAN_KMOD_VM_OP_MODE_IMMEDIATE, &op, 1);
   if (ret) {
      result = panvk_error(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY);
      goto err_return_va;
   }

   priv_bo->addr.dev = op.va.start;

   panvk_address_binding_report(dev, NULL, priv_bo->addr.dev,
                                pan_kmod_bo_size(priv_bo->bo),
                                VK_DEVICE_ADDRESS_BINDING_TYPE_BIND_EXT);

   if (dev->debug.decode_ctx) {
      pandecode_inject_mmap(dev->debug.decode_ctx, priv_bo->addr.dev,
                            priv_bo->addr.host, pan_kmod_bo_size(priv_bo->bo),
                            NULL);
   }

   return VK_SUCCESS;

err_return_va:
   if (!(dev->kmod.vm->flags & PAN_KMOD_VM_FLAG_AUTO_VA))
      panvk_as_free(dev, op.va.start, op.va.size);

   return result;
}

static void bo_normal_unbind(struct panvk_priv_bo *priv_bo)
{
   struct panvk_device *dev = priv_bo->dev;

   panvk_address_binding_report(dev, NULL, priv_bo->addr.dev,
                                pan_kmod_bo_size(priv_bo->bo),
                                VK_DEVICE_ADDRESS_BINDING_TYPE_UNBIND_EXT);

   if (dev->debug.decode_ctx) {
      pandecode_inject_free(dev->debug.decode_ctx, priv_bo->addr.dev,
                            pan_kmod_bo_size(priv_bo->bo));
   }

   struct pan_kmod_vm_op op = {
      .type = PAN_KMOD_VM_OP_TYPE_UNMAP,
      .va = {
         .start = priv_bo->addr.dev,
         .size = pan_kmod_bo_size(priv_bo->bo),
      },
   };
   ASSERTED int ret =
      pan_kmod_vm_bind(dev->kmod.vm, PAN_KMOD_VM_OP_MODE_IMMEDIATE, &op, 1);
   assert(!ret);

   if (!(dev->kmod.vm->flags & PAN_KMOD_VM_FLAG_AUTO_VA))
      panvk_as_free(dev, op.va.start, op.va.size);
}

static VkResult
bo_sync_bind(struct panvk_priv_bo *priv_bo)
{
   struct panvk_device *dev = priv_bo->dev;
   struct pan_kmod_bo *bo = priv_bo->bo;
   struct pan_kmod_vm_op op = {
      .type = PAN_KMOD_VM_OP_TYPE_MAP,
      .flags = PAN_KMOD_VM_OP_SYNCBUF,
      .va = {
         .start = PAN_KMOD_VM_MAP_AUTO_VA,
         .size = pan_kmod_bo_size(bo),
      },
      .map = {
         .bo = priv_bo->bo,
         .bo_offset = 0,
      },
   };
   int ret;

   ret = pan_kmod_vm_bind(dev->kmod.vm, PAN_KMOD_VM_OP_MODE_IMMEDIATE, &op, 1);
   if (ret)
      return panvk_error(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY);

   priv_bo->addr.sync = op.va.start;
   return VK_SUCCESS;
}

static void
bo_sync_unbind(struct panvk_priv_bo *priv_bo)
{
   struct panvk_device *dev = priv_bo->dev;

   struct pan_kmod_vm_op op = {
      .type = PAN_KMOD_VM_OP_TYPE_UNMAP,
      .flags = PAN_KMOD_VM_OP_SYNCBUF,
      .va = {
         .start = priv_bo->addr.sync,
         .size = pan_kmod_bo_size(priv_bo->bo),
      },
   };
   ASSERTED int ret =
      pan_kmod_vm_bind(dev->kmod.vm, PAN_KMOD_VM_OP_MODE_IMMEDIATE, &op, 1);
   assert(!ret);
}

static VkResult
bo_bind(struct panvk_priv_bo *priv_bo)
{
   struct panvk_device *dev = priv_bo->dev;
   bool sync_bind =
      dev->kmod.dev->props.supported_vm_op_flags & PAN_KMOD_VM_OP_SYNCBUF;
   VkResult result;

   switch (priv_bo->type) {
   case PANVK_PRIV_BO_TYPE_NORMAL:
      return bo_normal_bind(priv_bo);

   case PANVK_PRIV_BO_TYPE_SYNC:
      if (sync_bind)
         return bo_sync_bind(priv_bo);
      else {
         result = bo_normal_bind(priv_bo);
         if (result != VK_SUCCESS)
            return result;

         priv_bo->addr.sync = priv_bo->addr.dev;
         return VK_SUCCESS;
      }

   case PANVK_PRIV_BO_TYPE_SYNC_AND_GPU:
      result = bo_normal_bind(priv_bo);
      if (result != VK_SUCCESS)
         return result;

      if (sync_bind) {
         result = bo_sync_bind(priv_bo);
         if (result != VK_SUCCESS) {
            bo_normal_unbind(priv_bo);
            return result;
         }

         return VK_SUCCESS;
      } else {
         priv_bo->addr.sync = priv_bo->addr.dev;
         return VK_SUCCESS;
      }

   default:
      UNREACHABLE("Invalid BO type");
   }
}

static void
bo_unbind(struct panvk_priv_bo *priv_bo)
{
   struct panvk_device *dev = priv_bo->dev;
   bool sync_unbind =
      dev->kmod.dev->props.supported_vm_op_flags & PAN_KMOD_VM_OP_SYNCBUF;

   switch (priv_bo->type) {
   case PANVK_PRIV_BO_TYPE_NORMAL:
      bo_normal_unbind(priv_bo);
      return;

   case PANVK_PRIV_BO_TYPE_SYNC:
      if (sync_unbind)
         bo_sync_unbind(priv_bo);
      else
         bo_normal_unbind(priv_bo);
      return;

   case PANVK_PRIV_BO_TYPE_SYNC_AND_GPU:
      bo_normal_unbind(priv_bo);
      if (sync_unbind)
         bo_sync_unbind(priv_bo);

      return;

   default:
      UNREACHABLE("Invalid BO type");
   }
}

VkResult
panvk_priv_bo_create(struct panvk_device *dev, enum panvk_priv_bo_type type,
                     uint64_t size, uint32_t flags,
                     VkSystemAllocationScope scope, const char *label,
                     struct panvk_priv_bo **out)
{
   VkResult result;
   int ret;
   struct panvk_priv_bo *priv_bo =
      vk_zalloc(&dev->vk.alloc, sizeof(*priv_bo), 8, scope);

   if (!priv_bo)
      return panvk_error(dev, VK_ERROR_OUT_OF_HOST_MEMORY);

   struct pan_kmod_bo *bo =
      pan_kmod_bo_alloc(dev->kmod.dev, dev->kmod.vm, size, flags);
   if (!bo) {
      result = panvk_error(dev, VK_ERROR_OUT_OF_DEVICE_MEMORY);
      goto err_free_priv_bo;
   }

   priv_bo->bo = bo;
   priv_bo->dev = dev;
   priv_bo->type = type;

   if (label)
      pan_kmod_set_bo_label(dev->kmod.dev, bo, label);

   if (!(flags & PAN_KMOD_BO_FLAG_NO_MMAP)) {
      priv_bo->addr.host =
         pan_kmod_bo_mmap(bo, PROT_READ | PROT_WRITE, MAP_SHARED, NULL);
      if (priv_bo->addr.host == MAP_FAILED) {
         result = panvk_error(dev, VK_ERROR_OUT_OF_HOST_MEMORY);
         goto err_put_bo;
      }
   }

   result = bo_bind(priv_bo);
   if (result != VK_SUCCESS)
      goto err_munmap_bo;

   p_atomic_set(&priv_bo->refcnt, 1);

   *out = priv_bo;
   return VK_SUCCESS;

err_munmap_bo:
   if (priv_bo->addr.host) {
      ret = os_munmap(priv_bo->addr.host, pan_kmod_bo_size(bo));
      assert(!ret);
   }

err_put_bo:
   pan_kmod_bo_put(bo);

err_free_priv_bo:
   vk_free(&dev->vk.alloc, priv_bo);
   return result;
}

void
panvk_priv_bo_flush(struct panvk_priv_bo *priv_bo, size_t offset, size_t size)
{
   assert(priv_bo->addr.host != NULL);
   pan_kmod_queue_bo_map_sync(priv_bo->bo, offset, priv_bo->addr.host + offset,
                              size, PAN_KMOD_BO_SYNC_CPU_CACHE_FLUSH);
}

void
panvk_priv_bo_invalidate(struct panvk_priv_bo *priv_bo, size_t offset,
                         size_t size)
{
   assert(priv_bo->addr.host != NULL);
   pan_kmod_queue_bo_map_sync(priv_bo->bo, offset, priv_bo->addr.host + offset,
                              size,
                              PAN_KMOD_BO_SYNC_CPU_CACHE_FLUSH_AND_INVALIDATE);
}

static void
panvk_priv_bo_destroy(struct panvk_priv_bo *priv_bo)
{
   struct panvk_device *dev = priv_bo->dev;
   int ret;

   bo_unbind(priv_bo);

   if (priv_bo->addr.host) {
      ret = os_munmap(priv_bo->addr.host, pan_kmod_bo_size(priv_bo->bo));
      assert(!ret);
   }

   pan_kmod_bo_put(priv_bo->bo);
   vk_free(&dev->vk.alloc, priv_bo);
}

void
panvk_priv_bo_unref(struct panvk_priv_bo *priv_bo)
{
   if (!priv_bo || p_atomic_dec_return(&priv_bo->refcnt))
      return;

   panvk_priv_bo_destroy(priv_bo);
}
