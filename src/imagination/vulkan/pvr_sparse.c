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
#include "util/bitscan.h"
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

/* Standard 2D sparse block shapes (64KiB each), indexed by log2 of the texel
 * size in bytes. Required to report residencyStandard2DBlockShape.
 */
static const VkExtent3D pvr_sparse_2d_block_extents[] = {
   { 256, 256, 1 }, { 256, 128, 1 }, { 128, 128, 1 },
   { 128, 64, 1 },  { 64, 64, 1 },
};

bool pvr_sparse_image_residency_supported(
   const struct pvr_physical_device *pdevice)
{
   if (!pdevice->ws->features.supports_vm_bind)
      return false;

   /* TODO: Image residency is not supported when the kernel page size is
    * larger than 32KiB. A 1:1 block is one contiguous 64KiB range and could
    * be mapped, but this is not split per format; it is disabled for the
    * whole device.
    *
    * Why: a 2:1 block (e.g. 256x128 at 16bpp) is two 32KiB squares, A and B.
    * The twiddled layout interleaves the bits of x and y, so A and B are not
    * adjacent in memory: a square of another block sits between them.
    *
    *    twiddle order (4x4 texels, 2x2 squares)     2:1 block = A + B
    *
    *        x: 0  1   2  3
    *    y=0    0  2 | 8 10     A = offsets 0..3
    *    y=1    1  3 | 9 11     B = offsets 8..11
    *           -----+------    4..7 belong to another block
    *    y=2    4  6 |12 14
    *    y=3    5  7 |13 15
    *
    * Each square is therefore mapped on its own, as a 32KiB chunk. A map must
    * be a multiple of the kernel page size, so a chunk cannot be mapped when
    * the page size exceeds 32KiB.
    */
   if (pdevice->ws->page_size > PVR_SPARSE_BLOCK_SIZE / 2U)
      return false;

   return true;
}

/* The format must be supported for sparse residency, see
 * pvr_sparse_image_format_supported().
 */
VkExtent3D pvr_sparse_image_block_extent(VkFormat format)
{
   const uint32_t cpp = vk_format_get_blocksize(format);

   assert(util_is_power_of_two_nonzero(cpp));
   assert(util_logbase2(cpp) < ARRAY_SIZE(pvr_sparse_2d_block_extents));

   return pvr_sparse_2d_block_extents[util_logbase2(cpp)];
}

static bool pvr_sparse_residency_format_supported(
   const struct vk_features *features,
   const VkPhysicalDeviceImageFormatInfo2 *info)
{
   /* TODO: 3D needs twiddle_3d and 3D block shapes. 1D has no residency. */
   if (info->type != VK_IMAGE_TYPE_2D || !features->sparseResidencyImage2D)
      return false;

   /* TODO: Compressed and depth/stencil formats need their own block shapes
    * and mip tails. YCbCr is linear, which block mapping can't handle.
    */
   if (vk_format_is_compressed(info->format) ||
       vk_format_is_depth_or_stencil(info->format) ||
       vk_format_get_ycbcr_info(info->format)) {
      return false;
   }

   /* Only the standard 2D block shapes (1 to 16 byte texels). */
   const uint32_t cpp = vk_format_get_blocksize(info->format);

   return util_is_power_of_two_nonzero(cpp) &&
          util_logbase2(cpp) < ARRAY_SIZE(pvr_sparse_2d_block_extents);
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

   if ((info->flags & VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT) &&
       !pvr_sparse_residency_format_supported(features, info)) {
      return false;
   }

   return true;
}

VkDeviceSize pvr_sparse_image_alignment(const struct pvr_image *image)
{
   if (image->vk.create_flags & VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT)
      return MAX2(image->alignment, PVR_SPARSE_BLOCK_SIZE);

   return image->alignment;
}

static VkDeviceSize
pvr_sparse_image_opaque_layer_stride(const struct pvr_image *image)
{
   return align64(pvr_single_plane_const(image)->layer_size,
                  PVR_SPARSE_BLOCK_SIZE);
}

/* With residency, the memory the application binds follows an opaque layout
 * in which each layer is padded to a block multiple, so that mip tail offsets
 * and strides are block aligned. The image's address range is still only
 * total_size: pvr_sparse_fill_image_opaque_ops() translates opaque offsets to
 * the real layout and drops binds that fall in the padding.
 */
VkDeviceSize pvr_sparse_image_memory_size(const struct pvr_image *image)
{
   if (image->vk.create_flags & VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT) {
      return image->vk.array_layers *
             pvr_sparse_image_opaque_layer_stride(image);
   }

   return align64(image->total_size, image->alignment);
}

static uint32_t
pvr_sparse_image_mip_tail_first_lod(const struct pvr_image *image,
                                    VkExtent3D block_extent)
{
   for (uint32_t level = 0; level < image->vk.mip_levels; level++) {
      if (u_minify(image->vk.extent.width, level) < block_extent.width ||
          u_minify(image->vk.extent.height, level) < block_extent.height) {
         return level;
      }
   }

   return image->vk.mip_levels;
}

void pvr_sparse_image_get_memory_requirements(
   const struct pvr_image *image,
   VkSparseImageMemoryRequirements *const reqs)
{
   const struct pvr_image_plane *plane = pvr_single_plane_const(image);
   const VkExtent3D block_extent =
      pvr_sparse_image_block_extent(image->vk.format);
   const uint32_t mip_tail_first_lod =
      pvr_sparse_image_mip_tail_first_lod(image, block_extent);

   *reqs = (VkSparseImageMemoryRequirements){
      .formatProperties = {
         .aspectMask = vk_format_aspects(image->vk.format),
         .imageGranularity = block_extent,
      },
      .imageMipTailFirstLod = mip_tail_first_lod,
   };

   if (mip_tail_first_lod < image->vk.mip_levels) {
      const VkDeviceSize offset = plane->mip_levels[mip_tail_first_lod].offset;

      assert(util_is_aligned(plane->offset + offset, PVR_SPARSE_BLOCK_SIZE));

      reqs->imageMipTailOffset = plane->offset + offset;
      reqs->imageMipTailSize =
         align64(plane->layer_size - offset, PVR_SPARSE_BLOCK_SIZE);
      reqs->imageMipTailStride = pvr_sparse_image_opaque_layer_stride(image);
   }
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
   const bool residency = buffer->vk.create_flags &
                          VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT;

   vk_outarray_append_typed (struct pvr_winsys_vm_bind_op, out, op)
      pvr_sparse_fill_op(device, op, buffer->dev_addr, residency, bind);
}

static void pvr_sparse_fill_image_opaque_ops(struct pvr_device *device,
                                             pvr_vm_bind_op_array *out,
                                             const struct pvr_image *image,
                                             const VkSparseMemoryBind *bind)
{
   if (!(image->vk.create_flags & VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT)) {
      vk_outarray_append_typed (struct pvr_winsys_vm_bind_op, out, op)
         pvr_sparse_fill_op(device, op, image->dev_addr, false, bind);
      return;
   }

   const VkDeviceSize layer_size = pvr_single_plane_const(image)->layer_size;
   const VkDeviceSize stride = pvr_sparse_image_opaque_layer_stride(image);
   const VkDeviceSize end = bind->resourceOffset + bind->size;
   VkDeviceSize offset = bind->resourceOffset;

   while (offset < end) {
      const VkDeviceSize layer = offset / stride;
      const VkDeviceSize layer_offset = offset % stride;
      const VkDeviceSize next = MIN2(end, (layer + 1) * stride);

      if (layer_offset < layer_size) {
         const VkSparseMemoryBind layer_bind = {
            .resourceOffset = layer * layer_size + layer_offset,
            .size = MIN2(next - offset, layer_size - layer_offset),
            .memory = bind->memory,
            .memoryOffset =
               bind->memoryOffset + (offset - bind->resourceOffset),
         };

         vk_outarray_append_typed (struct pvr_winsys_vm_bind_op, out, op)
            pvr_sparse_fill_op(device, op, image->dev_addr, true, &layer_bind);
      }

      offset = next;
   }
}

/* Must match usclib_twiddle2d().
 *
 * TODO: The same layout is computed in two places. That one is shader (CL)
 * code, so sharing it is awkward; keep a separate copy for now.
 */
static uint64_t
pvr_sparse_twiddle_2d(uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
   const uint32_t common_bits = util_logbase2(MIN2(width, height));
   uint64_t offset = (uint64_t)((x | y) >> common_bits) << (2U * common_bits);

   for (uint32_t i = 0; i < common_bits; i++) {
      offset |= (uint64_t)((y >> i) & 1U) << (2U * i);
      offset |= (uint64_t)((x >> i) & 1U) << (2U * i + 1U);
   }

   return offset;
}

static void pvr_sparse_fill_image_ops(pvr_vm_bind_op_array *out,
                                      const struct pvr_image *image,
                                      const VkSparseImageMemoryBind *bind)
{
   const struct pvr_image_plane *plane = pvr_single_plane_const(image);
   const uint32_t level = bind->subresource.mipLevel;
   const struct pvr_mip_level *mip_level = &plane->mip_levels[level];
   const VkExtent3D block_extent =
      pvr_sparse_image_block_extent(image->vk.format);
   const uint32_t cpp = vk_format_get_blocksize(image->vk.format);
   const uint32_t level_width = u_minify(plane->physical_extent.width, level);
   const uint32_t level_height = u_minify(plane->physical_extent.height, level);
   const uint32_t side = MIN2(block_extent.width, block_extent.height);
   const uint32_t chunks_x = block_extent.width / side;
   const uint32_t chunks_y = block_extent.height / side;
   const uint64_t chunk_size = (uint64_t)side * side * cpp;
   const pvr_dev_addr_t level_addr = PVR_DEV_ADDR_OFFSET(
      image->dev_addr,
      plane->offset + bind->subresource.arrayLayer * plane->layer_size +
         mip_level->offset);
   const uint32_t blocks_x =
      DIV_ROUND_UP(bind->extent.width, block_extent.width);
   const uint32_t blocks_y =
      DIV_ROUND_UP(bind->extent.height, block_extent.height);
   VkDeviceSize memory_offset = bind->memoryOffset;

   assert(side <= MIN2(level_width, level_height));

   for (uint32_t b = 0; b < blocks_x * blocks_y; b++) {
      const uint32_t block_x =
         bind->offset.x + (b % blocks_x) * block_extent.width;
      const uint32_t block_y =
         bind->offset.y + (b / blocks_x) * block_extent.height;

      for (uint32_t c = 0; c < chunks_x * chunks_y; c++) {
         const uint32_t x = block_x + (c % chunks_x) * side;
         const uint32_t y = block_y + (c / chunks_x) * side;

         vk_outarray_append_typed (struct pvr_winsys_vm_bind_op, out, op) {
            const uint64_t offset =
               pvr_sparse_twiddle_2d(x, y, level_width, level_height) * cpp;

            *op = (struct pvr_winsys_vm_bind_op){
               .type = PVR_WINSYS_VM_BIND_OP_MAP_SPARSE,
               .dev_addr = PVR_DEV_ADDR_OFFSET(level_addr, offset),
               .size = chunk_size,
            };

            if (bind->memory != VK_NULL_HANDLE) {
               VK_FROM_HANDLE(pvr_device_memory, mem, bind->memory);

               op->type = PVR_WINSYS_VM_BIND_OP_MAP;
               op->bo = mem->bo;
               op->bo_offset = memory_offset;
            }
         }

         memory_offset += chunk_size;
      }
   }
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

   for (uint32_t i = 0; i < submit->image_bind_count; i++) {
      const VkSparseImageMemoryBindInfo *info = &submit->image_binds[i];
      VK_FROM_HANDLE(pvr_image, image, info->image);

      for (uint32_t j = 0; j < info->bindCount; j++)
         pvr_sparse_fill_image_ops(out, image, &info->pBinds[j]);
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
