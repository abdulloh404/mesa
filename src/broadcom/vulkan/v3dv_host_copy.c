/*
 * Copyright © 2026 Igalia S.L.
 * SPDX-License-Identifier: MIT
 */

#include "v3dv_device.h"
#include "v3dv_entrypoints.h"
#include "v3dv_image.h"

#include "util/box.h"
#include "util/cache_ops.h"
#include "vk_format.h"
#include "vk_log.h"

/* A rectangle in blocks (== texels for uncompressed formats). */
struct blk_rect {
   int32_t x, y;
   uint32_t w, h;
};

static struct blk_rect
texels_to_blocks(const struct v3dv_image *image, uint8_t plane,
                 VkOffset3D off, VkExtent3D ext)
{
   const VkFormat f = image->planes[plane].vk_format;
   const uint32_t bw = vk_format_get_blockwidth(f);
   const uint32_t bh = vk_format_get_blockheight(f);

   /* V3D stores the four samples of a texel in a 2x2 block. The image layout
    * counts samples for 4x MSAA and blocks for compressed formats, so convert
    * the texel coordinates to those units.
    */
   uint32_t scale = image->vk.samples == VK_SAMPLE_COUNT_4_BIT ? 2 : 1;
   return (struct blk_rect) {
      .x = off.x * scale / bw,
      .y = off.y * scale / bh,
      .w = DIV_ROUND_UP(ext.width * scale, bw),
      .h = DIV_ROUND_UP(ext.height * scale, bh),
   };
}

/* Returns the CPU address of the start of the memory object bound to a plane.
 * We never unmap: the driver can map BOs internally and the app may have
 * mapped the same memory.
 */
static VkResult
map_plane(struct v3dv_device *device, const struct v3dv_image *image,
          uint8_t plane, uint8_t **base)
{
   struct v3dv_device_memory *mem = image->planes[plane].mem;
   if (!mem || !mem->bo)
      return vk_error(device, VK_ERROR_MEMORY_MAP_FAILED);

   mtx_lock(&device->pdevice->mutex);
   bool mapped = v3dv_bo_map_unsynchronized(device, mem->bo, mem->bo->size);
   *base = mem->bo->map;
   mtx_unlock(&device->pdevice->mutex);
   if (!mapped)
      return vk_error(device, VK_ERROR_MEMORY_MAP_FAILED);

   return VK_SUCCESS;
}

static VkResult
finish_image_sync(struct v3dv_device *device, enum v3dv_bo_sync_type type,
                  VkResult result)
{
   if (util_has_cache_ops()) {
      if (type == V3DV_BO_SYNC_CPU_CACHE_FLUSH)
         util_post_flush_fence();
      else
         util_post_flush_inval_fence();
      return result;
   }

   VkResult flush_result = v3dv_flush_bo_map_syncs(device);
   return result == VK_SUCCESS ? flush_result : result;
}

/* An Arm fence covers only this thread's cache ops. Finish the range here. */
static VkResult
sync_image_range(struct v3dv_device *device, struct v3dv_bo *bo,
                 uint8_t *base, uint64_t offset, uint64_t size,
                 enum v3dv_bo_sync_type type)
{
   if (!(bo->flags & DRM_V3D_BO_WB_MMAP))
      return VK_SUCCESS;

   VkResult result = v3dv_queue_bo_map_sync(device, bo, offset,
                                            base + offset, size, type);
   return finish_image_sync(device, type, result);
}

/* Sync the ranges covering the copy rectangle.
 *
 * For raster images, row is the byte offset of the rectangle's top-left
 * block.
 *
 *                 Start            End (exclusive)
 *   First row     row              row + row_size
 *   Second row    row + stride     row + stride + row_size
 *
 * For tiled images, sync each 64-byte utile that intersects the rectangle.
 */
static VkResult
sync_image_blocks(struct v3dv_device *device, struct v3dv_bo *bo,
                  uint8_t *base, uint64_t offset,
                  const struct v3d_resource_slice *slice, uint32_t cpp,
                  struct blk_rect rect, enum v3dv_bo_sync_type type)
{
   if (!(bo->flags & DRM_V3D_BO_WB_MMAP))
      return VK_SUCCESS;

   uint64_t row_size = (uint64_t)rect.w * cpp;
   VkResult result = VK_SUCCESS;
   if (slice->tiling == V3D_TILING_RASTER) {
      uint64_t row = offset + (uint64_t)rect.y * slice->stride + rect.x * cpp;
      if (row_size == slice->stride)
         return sync_image_range(device, bo, base, row, row_size * rect.h, type);

      for (uint32_t y = 0; y < rect.h; y++, row += slice->stride) {
         result = v3dv_queue_bo_map_sync(device, bo, row, base + row,
                                         row_size, type);
         if (result != VK_SUCCESS)
            break;
      }
   } else {
      bool full_slice = rect.x == 0 && rect.y == 0 &&
                        row_size == slice->stride &&
                        rect.h == slice->padded_height;
      if (full_slice)
         return sync_image_range(device, bo, base, offset, slice->size, type);

      /* A utile is a contiguous 64-byte block in all V3D tilings. */
      uint32_t uw = v3d_utile_width(cpp);
      uint32_t uh = v3d_utile_height(cpp);
      uint32_t x0 = rect.x & ~(uw - 1);
      uint32_t x1 = rect.x + rect.w;
      uint32_t y0 = rect.y & ~(uh - 1);
      uint32_t y1 = rect.y + rect.h;

      for (uint32_t y = y0; y < y1 && result == VK_SUCCESS; y += uh) {
         for (uint32_t x = x0; x < x1; x += uw) {
            uint64_t utile = offset +
               v3d_tiled_image_pixel_offset(slice->tiling, cpp,
                                            slice->padded_height, x, y);
            result = v3dv_queue_bo_map_sync(device, bo, utile,
                                            base + utile, 64, type);
            if (result != VK_SUCCESS)
               break;
         }
      }
   }

   return finish_image_sync(device, type, result);
}

/* "Slices" are depth slices for 3D images and array layers otherwise. */
static void
slice_range(const struct v3dv_image *image, const VkImageSubresourceLayers *sub,
            VkOffset3D offset, VkExtent3D extent,
            uint32_t *first, uint32_t *count)
{
   if (image->vk.image_type == VK_IMAGE_TYPE_3D) {
      *first = offset.z;
      *count = extent.depth;
   } else {
      *first = sub->baseArrayLayer;
      *count = vk_image_subresource_layer_count(&image->vk, sub);
   }
}

/* V3D packs stencil in byte 0 and depth in bytes 1-3. The linear host
 * layouts are S8 and X8_D24. Access only the selected aspect in the image.
 */
static void
copy_packed_aspect(uint8_t *image, uint8_t *host, VkImageAspectFlags aspect,
                   bool to_image)
{
   if (aspect == VK_IMAGE_ASPECT_STENCIL_BIT) {
      if (to_image)
         image[0] = host[0];
      else
         host[0] = image[0];
   } else {
      assert(aspect == VK_IMAGE_ASPECT_DEPTH_BIT);
      if (to_image) {
         memcpy(image + 1, host, 3);
      } else {
         memcpy(host, image + 1, 3);
         host[3] = 0;
      }
   }
}

static void
copy_packed_aspect_rect(uint8_t *image, uint8_t *host,
                        const struct v3d_resource_slice *slice,
                        struct blk_rect r, uint32_t host_row_stride,
                        VkImageAspectFlags aspect, bool to_image)
{
   uint32_t host_cpp = aspect == VK_IMAGE_ASPECT_STENCIL_BIT ? 1 : 4;
   bool raster = slice->tiling == V3D_TILING_RASTER;

   for (uint32_t y = 0; y < r.h; y++) {
      uint32_t image_y = r.y + y;
      uint8_t *row = host + (size_t)y * host_row_stride;
      for (uint32_t x = 0; x < r.w; x++) {
         uint32_t image_x = r.x + x;
         size_t offset;
         if (raster) {
            offset = (size_t)image_y * slice->stride + (size_t)image_x * 4;
         } else {
            offset = v3d_tiled_image_pixel_offset(slice->tiling, 4,
                                                  slice->padded_height,
                                                  image_x, image_y);
         }

         copy_packed_aspect(image + offset, row + x * host_cpp, aspect,
                            to_image);
      }
   }
}

/* Copies a block rectangle of `slice_count` slices between the image and a
 * linear host buffer. `host` is the top-left of the rectangle in the first
 * slice.
 */
static VkResult
copy_blocks(struct v3dv_device *device, struct v3dv_image *image,
            uint8_t plane, uint32_t level, struct blk_rect r,
            uint32_t first_slice, uint32_t slice_count,
            void *host, uint32_t host_row_stride, size_t host_slice_stride,
            bool to_image, VkImageAspectFlags aspect)
{
   const uint32_t cpp = image->planes[plane].cpp;   /* bytes per block */
   const struct v3d_resource_slice *slice =
      &image->planes[plane].slices[level];

   uint8_t *base;
   VkResult result = map_plane(device, image, plane, &base);
   if (result != VK_SUCCESS)
      return result;

   struct pipe_box box = {
      .x = r.x, .y = r.y, .width = r.w, .height = r.h,
   };

   struct v3dv_bo *bo = image->planes[plane].mem->bo;
   for (uint32_t i = 0; i < slice_count; i++) {
      /* v3dv_layer_offset() already includes planes[plane].mem_offset */
      uint64_t offset = v3dv_layer_offset(image, level,
                                          first_slice + i, plane);
      uint8_t *gpu = base + offset;
      uint8_t *cpu = (uint8_t *)host + i * host_slice_stride;

      result = sync_image_blocks(device, bo, base, offset, slice, cpp, r,
                                 V3DV_BO_SYNC_CPU_CACHE_FLUSH_AND_INVALIDATE);
      if (result != VK_SUCCESS)
         return result;

      if (aspect) {
         copy_packed_aspect_rect(gpu, cpu, slice, r, host_row_stride, aspect,
                                 to_image);
      } else if (slice->tiling == V3D_TILING_RASTER) {
         for (uint32_t row = 0; row < r.h; row++) {
            uint8_t *gpu_row = gpu + (size_t)(r.y + row) * slice->stride +
                              (size_t)r.x * cpp;
            uint8_t *cpu_row = cpu + (size_t)row * host_row_stride;
            if (to_image)
               memcpy(gpu_row, cpu_row, (size_t)r.w * cpp);
            else
               memcpy(cpu_row, gpu_row, (size_t)r.w * cpp);
         }
      } else if (to_image) {
         v3d_store_tiled_image(gpu, slice->stride, cpu, host_row_stride,
                               slice->tiling, cpp, slice->padded_height, &box);
      } else {
         v3d_load_tiled_image(cpu, host_row_stride, gpu, slice->stride,
                              slice->tiling, cpp, slice->padded_height, &box);
      }

      if (to_image) {
         result = sync_image_blocks(device, bo, base, offset, slice, cpp, r,
                                    V3DV_BO_SYNC_CPU_CACHE_FLUSH);
         if (result != VK_SUCCESS)
            return result;
      }
   }

   return VK_SUCCESS;
}

/* Size in bytes of one memcpy'd subresource, as reported by
 * vkGetImageSubresourceLayout2.
 */
static size_t
subresource_memcpy_size(struct v3dv_device *device, struct v3dv_image *image,
                        VkImageAspectFlags aspect, uint32_t level)
{
   const VkImageSubresource2KHR sub2 = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_SUBRESOURCE_2_KHR,
      .imageSubresource = {
         .aspectMask = aspect, .mipLevel = level, .arrayLayer = 0,
      },
   };
   VkSubresourceLayout2KHR layout2 = {
      .sType = VK_STRUCTURE_TYPE_SUBRESOURCE_LAYOUT_2_KHR,
   };
   v3dv_GetImageSubresourceLayout2KHR(v3dv_device_to_handle(device),
                                      v3dv_image_to_handle(image),
                                      &sub2, &layout2);
   return layout2.subresourceLayout.size;
}

/* VK_HOST_IMAGE_COPY_MEMCPY_BIT: copy the raw bytes of each subresource.
 * The spec doesn't say how several layers are arranged in host memory, so
 * they are packed back to back, VkSubresourceHostMemcpySize bytes each.
 */
static VkResult
memcpy_layers(struct v3dv_device *device, struct v3dv_image *image,
              const VkImageSubresourceLayers *sub, void *host, bool to_image)
{
   const uint8_t plane = v3dv_plane_from_aspect(sub->aspectMask);

   uint8_t *base;
   VkResult result = map_plane(device, image, plane, &base);
   if (result != VK_SUCCESS)
      return result;

   const size_t size =
      subresource_memcpy_size(device, image, sub->aspectMask, sub->mipLevel);
   const uint32_t layers = vk_image_subresource_layer_count(&image->vk, sub);

   /* 3D images are copied as a single subresource. */
   assert(image->vk.image_type != VK_IMAGE_TYPE_3D ||
          (sub->baseArrayLayer == 0 && layers == 1));

   struct v3dv_bo *bo = image->planes[plane].mem->bo;
   for (uint32_t i = 0; i < layers; i++) {
      uint64_t offset = v3dv_layer_offset(image, sub->mipLevel,
                                          sub->baseArrayLayer + i, plane);
      uint8_t *gpu = base + offset;
      uint8_t *cpu = (uint8_t *)host + i * size;

      result = sync_image_range(device, bo, base, offset, size,
                                V3DV_BO_SYNC_CPU_CACHE_FLUSH_AND_INVALIDATE);
      if (result != VK_SUCCESS)
         return result;

      if (image->vk.format == VK_FORMAT_D24_UNORM_S8_UINT) {
         /* Keep the swizzled addresses and copy only the selected bytes. */
         bool stencil = sub->aspectMask == VK_IMAGE_ASPECT_STENCIL_BIT;
         size_t start = stencil ? 0 : 1;
         size_t bytes = stencil ? 1 : 3;
         assert(stencil || sub->aspectMask == VK_IMAGE_ASPECT_DEPTH_BIT);
         assert(size % 4 == 0);
         for (size_t byte = start; byte < size; byte += 4) {
            if (to_image)
               memcpy(gpu + byte, cpu + byte, bytes);
            else
               memcpy(cpu + byte, gpu + byte, bytes);
         }
      } else if (to_image) {
         memcpy(gpu, cpu, size);
      } else {
         memcpy(cpu, gpu, size);
      }

      if (to_image) {
         result = sync_image_range(device, bo, base, offset, size,
                                   V3DV_BO_SYNC_CPU_CACHE_FLUSH);
         if (result != VK_SUCCESS)
            return result;
      }
   }

   return VK_SUCCESS;
}

static VkResult
copy_memory_region(struct v3dv_device *device, struct v3dv_image *image,
                   const VkImageSubresourceLayers *sub,
                   VkOffset3D offset, VkExtent3D extent,
                   const struct vk_image_buffer_layout *mem_layout,
                   void *host, VkHostImageCopyFlags flags, bool to_image)
{
   if (flags & VK_HOST_IMAGE_COPY_MEMCPY_BIT)
      return memcpy_layers(device, image, sub, host, to_image);

   const uint8_t plane = v3dv_plane_from_aspect(sub->aspectMask);

   const bool partial =
      (image->vk.format == VK_FORMAT_D24_UNORM_S8_UINT &&
       (sub->aspectMask == VK_IMAGE_ASPECT_DEPTH_BIT ||
        sub->aspectMask == VK_IMAGE_ASPECT_STENCIL_BIT)) ||
      image->vk.format == VK_FORMAT_X8_D24_UNORM_PACK32;

   assert(partial ||
          mem_layout->element_size_B == image->planes[plane].cpp);

   uint32_t first, count;
   slice_range(image, sub, offset, extent, &first, &count);

   /* Host memory makes no distinction between array layers and depth
    * slices, image_stride_B applies to both. */
   return copy_blocks(device, image, plane, sub->mipLevel,
                      texels_to_blocks(image, plane, offset, extent),
                      first, count,
                      host, mem_layout->row_stride_B,
                      mem_layout->image_stride_B, to_image,
                      partial ? sub->aspectMask : 0);
}

VKAPI_ATTR VkResult VKAPI_CALL
v3dv_CopyMemoryToImage(VkDevice _device, const VkCopyMemoryToImageInfo *pInfo)
{
   V3DV_FROM_HANDLE(v3dv_device, device, _device);
   V3DV_FROM_HANDLE(v3dv_image, image, pInfo->dstImage);

   for (uint32_t i = 0; i < pInfo->regionCount; i++) {
      const VkMemoryToImageCopy *r = &pInfo->pRegions[i];
      const struct vk_image_buffer_layout layout =
         vk_memory_to_image_copy_layout(&image->vk, r);
      VkResult result =
         copy_memory_region(device, image, &r->imageSubresource,
                            r->imageOffset, r->imageExtent, &layout,
                            (void *)r->pHostPointer, pInfo->flags, true);
      if (result != VK_SUCCESS)
         return result;
   }
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
v3dv_CopyImageToMemory(VkDevice _device, const VkCopyImageToMemoryInfo *pInfo)
{
   V3DV_FROM_HANDLE(v3dv_device, device, _device);
   V3DV_FROM_HANDLE(v3dv_image, image, pInfo->srcImage);

   for (uint32_t i = 0; i < pInfo->regionCount; i++) {
      const VkImageToMemoryCopy *r = &pInfo->pRegions[i];
      const struct vk_image_buffer_layout layout =
         vk_image_to_memory_copy_layout(&image->vk, r);
      VkResult result =
         copy_memory_region(device, image, &r->imageSubresource,
                            r->imageOffset, r->imageExtent, &layout,
                            r->pHostPointer, pInfo->flags, false);
      if (result != VK_SUCCESS)
         return result;
   }
   return VK_SUCCESS;
}

/* Image to image goes through a ~64KiB linear temporary, band by band:
 * bounded memory, and correct even when src and dst are the same image.
 */
VKAPI_ATTR VkResult VKAPI_CALL
v3dv_CopyImageToImage(VkDevice _device, const VkCopyImageToImageInfo *pInfo)
{
   V3DV_FROM_HANDLE(v3dv_device, device, _device);
   V3DV_FROM_HANDLE(v3dv_image, src, pInfo->srcImage);
   V3DV_FROM_HANDLE(v3dv_image, dst, pInfo->dstImage);

   for (uint32_t i = 0; i < pInfo->regionCount; i++) {
      const VkImageCopy2 *r = &pInfo->pRegions[i];

      const uint8_t src_plane =
         v3dv_plane_from_aspect(r->srcSubresource.aspectMask);
      const uint8_t dst_plane =
         v3dv_plane_from_aspect(r->dstSubresource.aspectMask);

      const VkImageAspectFlags src_aspect = r->srcSubresource.aspectMask;
      const VkImageAspectFlags dst_aspect = r->dstSubresource.aspectMask;

      /* Single-aspect copies of D24S8 go through copy_blocks' partial path. */
      const bool src_partial =
         (src->vk.format == VK_FORMAT_D24_UNORM_S8_UINT &&
          (src_aspect == VK_IMAGE_ASPECT_DEPTH_BIT ||
           src_aspect == VK_IMAGE_ASPECT_STENCIL_BIT)) ||
         src->vk.format == VK_FORMAT_X8_D24_UNORM_PACK32;
      const bool dst_partial =
         (dst->vk.format == VK_FORMAT_D24_UNORM_S8_UINT &&
          (dst_aspect == VK_IMAGE_ASPECT_DEPTH_BIT ||
           dst_aspect == VK_IMAGE_ASPECT_STENCIL_BIT)) ||
         dst->vk.format == VK_FORMAT_X8_D24_UNORM_PACK32;

      /* Bytes per texel in the tmp buffer: the single-aspect host size when
       * partial (4 for X8_D24, 1 for S8), otherwise the plane's block size. */
      const uint32_t src_cpp =
         src_partial ? (src_aspect == VK_IMAGE_ASPECT_STENCIL_BIT ? 1 : 4)
                     : src->planes[src_plane].cpp;
      const uint32_t dst_cpp =
         dst_partial ? (dst_aspect == VK_IMAGE_ASPECT_STENCIL_BIT ? 1 : 4)
                     : dst->planes[dst_plane].cpp;
      assert(src_cpp == dst_cpp);
      const uint32_t cpp = src_cpp;

      uint32_t src_first, src_count, dst_first, dst_count;
      slice_range(src, &r->srcSubresource, r->srcOffset, r->extent,
                  &src_first, &src_count);
      slice_range(dst, &r->dstSubresource, r->dstOffset, r->extent,
                  &dst_first, &dst_count);
      const uint32_t count = MIN2(src_count, dst_count);

      const bool d24s8_single_aspect =
         src->vk.format == VK_FORMAT_D24_UNORM_S8_UINT &&
         (src_aspect == VK_IMAGE_ASPECT_DEPTH_BIT ||
          src_aspect == VK_IMAGE_ASPECT_STENCIL_BIT);

      if ((pInfo->flags & VK_HOST_IMAGE_COPY_MEMCPY_BIT) &&
          !d24s8_single_aspect) {
         /* Raw copy. Sizes must match. */
         uint8_t *src_base, *dst_base;
         VkResult res = map_plane(device, src, src_plane, &src_base);
         if (res == VK_SUCCESS)
            res = map_plane(device, dst, dst_plane, &dst_base);
         if (res != VK_SUCCESS)
            return res;

         const size_t size = subresource_memcpy_size(
            device, src, r->srcSubresource.aspectMask,
            r->srcSubresource.mipLevel);
         assert(size == subresource_memcpy_size(
                   device, dst, r->dstSubresource.aspectMask,
                   r->dstSubresource.mipLevel));

         const bool is_3d = src->vk.image_type == VK_IMAGE_TYPE_3D;
         const uint32_t n = is_3d ? 1 : count;
         /* VUID-VkCopyImageToImageInfo-{src,dst}Offset-09114 and
          * VUID-VkCopyImageToImageInfo-{src,dst}Image-09115: with
          * VK_HOST_IMAGE_COPY_MEMCPY_BIT the offsets are 0 and the extent covers
          * the whole subresource. For 3D images VkSubresourceLayout::size spans
          * all depth slices, so a single memcpy from slice 0 is exact and
          * offset.z / extent.depth need no special handling.
          */
         for (uint32_t s = 0; s < n; s++) {
            uint64_t src_offset =
               v3dv_layer_offset(src, r->srcSubresource.mipLevel,
                                 is_3d ? 0 : src_first + s, src_plane);
            uint64_t dst_offset =
               v3dv_layer_offset(dst, r->dstSubresource.mipLevel,
                                 is_3d ? 0 : dst_first + s, dst_plane);
            struct v3dv_bo *src_bo = src->planes[src_plane].mem->bo;
            struct v3dv_bo *dst_bo = dst->planes[dst_plane].mem->bo;

            res = sync_image_range(device, src_bo, src_base, src_offset, size,
                                   V3DV_BO_SYNC_CPU_CACHE_FLUSH_AND_INVALIDATE);
            if (res == VK_SUCCESS)
               res = sync_image_range(device, dst_bo, dst_base, dst_offset, size,
                                      V3DV_BO_SYNC_CPU_CACHE_FLUSH_AND_INVALIDATE);
            if (res != VK_SUCCESS)
               return res;

            memcpy(dst_base + dst_offset, src_base + src_offset, size);

            res = sync_image_range(device, dst_bo, dst_base, dst_offset, size,
                                   V3DV_BO_SYNC_CPU_CACHE_FLUSH);
            if (res != VK_SUCCESS)
               return res;
         }
         continue;
      }

      /* The extent is in units of the source image, also when copying
       * between compressed and uncompressed formats, so both rectangles
       * cover the same number of blocks. Only the destination origin is
       * converted with the destination's block size.
       */
      const struct blk_rect sr =
         texels_to_blocks(src, src_plane, r->srcOffset, r->extent);
      struct blk_rect dr =
         texels_to_blocks(dst, dst_plane, r->dstOffset, r->extent);
      assert(dr.w == sr.w && dr.h == sr.h);

      const size_t row_B = (size_t)sr.w * cpp;
      const uint32_t band_h = MAX2(1u, (uint32_t)(65536 / row_B));

      void *tmp = vk_alloc(&device->vk.alloc, row_B * MIN2(band_h, sr.h), 8,
                           VK_SYSTEM_ALLOCATION_SCOPE_COMMAND);
      if (!tmp)
         return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

      VkResult result = VK_SUCCESS;
      for (uint32_t s = 0; s < count && result == VK_SUCCESS; s++) {
         for (uint32_t y = 0; y < sr.h; y += band_h) {
            const uint32_t h = MIN2(band_h, sr.h - y);

            struct blk_rect sb = { sr.x, sr.y + y, sr.w, h };
            struct blk_rect db = { dr.x, dr.y + y, dr.w, h };

            result = copy_blocks(device, src, src_plane,
                                 r->srcSubresource.mipLevel, sb,
                                 src_first + s, 1, tmp, row_B, 0, false,
                                 src_partial ? src_aspect : 0);
            if (result == VK_SUCCESS) {
               result = copy_blocks(device, dst, dst_plane,
                                    r->dstSubresource.mipLevel, db,
                                    dst_first + s, 1, tmp, row_B, 0, true,
                                    dst_partial ? dst_aspect : 0);
            }
            if (result != VK_SUCCESS)
               break;
         }
      }

      vk_free(&device->vk.alloc, tmp);
      if (result != VK_SUCCESS)
         return result;
   }

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
v3dv_TransitionImageLayout(VkDevice device, uint32_t transitionCount,
                           const VkHostImageLayoutTransitionInfo *pTransitions)
{
   /* V3D has no layout-dependent metadata: this is a no-op. */
   return VK_SUCCESS;
}
