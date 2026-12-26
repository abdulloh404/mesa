/*
 * Copyright © 2026 BayLibre
 * SPDX-License-Identifier: MIT
 */

#include "pvr_android.h"
#include "pvr_device.h"
#include "pvr_image.h"
#include "pvr_physical_device.h"
#include "pvr_winsys.h"

#include <cutils/native_handle.h>
#include <vndk/hardware_buffer.h>

#include "drm-uapi/drm_fourcc.h"

#include "util/u_math.h"
#include "vk_android.h"
#include "vk_format.h"
#include "vk_log.h"
#include "vk_util.h"
#include "vulkan/vk_android_native_buffer.h"

static VkResult pvr_validate_gralloc_layout(
   const struct pvr_device *device,
   VkFormat format,
   VkExtent3D extent,
   uint32_t layers,
   const VkImageDrmFormatModifierExplicitCreateInfoEXT *mod)
{
   if (mod->drmFormatModifier != DRM_FORMAT_MOD_LINEAR ||
       mod->drmFormatModifierPlaneCount != 1 || format == VK_FORMAT_UNDEFINED ||
       vk_format_get_plane_count(format) != 1 ||
       vk_format_is_compressed(format))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   const VkSubresourceLayout *layout = mod->pPlaneLayouts;
   const uint32_t cpp = vk_format_get_blocksize(format);
   const unsigned align_px =
      pvr_get_pbe_stride_align(&device->pdevice->dev_info);
   if (layout->offset || layout->rowPitch > UINT32_MAX / extent.height ||
       layout->rowPitch < (uint64_t)extent.width * cpp ||
       layout->rowPitch % (cpp * align_px))
      return VK_ERROR_INVALID_DRM_FORMAT_MODIFIER_PLANE_LAYOUT_EXT;

   if (layers > 1 &&
       layout->arrayPitch !=
          align64(layout->rowPitch * extent.height, device->ws->page_size))
      return VK_ERROR_INVALID_EXTERNAL_HANDLE;

   return VK_SUCCESS;
}

static VkResult pvr_android_anb_image_init(struct pvr_device *device,
                                           struct pvr_image *image,
                                           const VkImageCreateInfo *pCreateInfo,
                                           const VkNativeBufferANDROID *anb)
{
   VkImageDrmFormatModifierExplicitCreateInfoEXT mod;
   VkSubresourceLayout layout;
   VkImageCreateInfo info = *pCreateInfo;

   if (anb->stride < 0 || (uint32_t)anb->stride < info.extent.width)
      return VK_ERROR_INVALID_DRM_FORMAT_MODIFIER_PLANE_LAYOUT_EXT;

   /* A deferred bind supplies the native buffer in VkBindImageMemoryInfo. */
   info.pNext = anb;
   VkResult result = vk_android_get_anb_layout(&info, &mod, &layout, 1);
   if (result != VK_SUCCESS)
      return result;

   result = pvr_validate_gralloc_layout(device,
                                        info.format,
                                        info.extent,
                                        info.arrayLayers,
                                        &mod);
   if (result != VK_SUCCESS)
      return result;

   mod.pNext = pCreateInfo->pNext;
   info.tiling = image->vk.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
   info.pNext = &mod;
   pvr_image_init(device, &info, image);
   return VK_SUCCESS;
}

static VkResult pvr_android_ahb_image_init(struct pvr_device *device,
                                           struct pvr_image *image,
                                           const VkImageCreateInfo *pCreateInfo)
{
   if (image->vk.tiling == VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT) {
      pvr_image_init(device, pCreateInfo, image);
      return VK_SUCCESS;
   }

   const uint64_t linear_modifier = DRM_FORMAT_MOD_LINEAR;
   const VkImageDrmFormatModifierListCreateInfoEXT mod_list = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT,
      .pNext = pCreateInfo->pNext,
      .drmFormatModifierCount = 1,
      .pDrmFormatModifiers = &linear_modifier,
   };
   VkImageCreateInfo info = *pCreateInfo;
   info.tiling = image->vk.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
   info.pNext = &mod_list;
   pvr_image_init(device, &info, image);
   return VK_SUCCESS;
}

VkResult pvr_android_image_init(struct pvr_device *device,
                                struct pvr_image *image,
                                const VkImageCreateInfo *pCreateInfo,
                                const VkAllocationCallbacks *pAllocator)
{
   if (vk_image_is_android_hardware_buffer(&image->vk))
      return pvr_android_ahb_image_init(device, image, pCreateInfo);

   if (vk_image_is_android_native_buffer(&image->vk)) {
      const VkNativeBufferANDROID *anb =
         vk_find_struct_const(pCreateInfo->pNext, NATIVE_BUFFER_ANDROID);
      VkResult result =
         pvr_android_anb_image_init(device, image, pCreateInfo, anb);
      if (result != VK_SUCCESS)
         return result;

      return vk_android_import_anb(&device->vk,
                                   pCreateInfo,
                                   pAllocator,
                                   &image->vk);
   }

   assert(vk_image_is_android_native_buffer_alias(&image->vk));
   image->anb_alloc = pAllocator ? *pAllocator : device->vk.alloc;
   pvr_image_init(device, pCreateInfo, image);
   return vk_android_init_deferred_image(&device->vk,
                                         &image->vk,
                                         pCreateInfo,
                                         pAllocator);
}

VkResult pvr_android_bind_image_memory(struct pvr_device *device,
                                       struct pvr_image *image,
                                       const VkBindImageMemoryInfo *info,
                                       struct pvr_device_memory **mem,
                                       VkDeviceSize *offset)
{
   if (vk_image_is_android_hardware_buffer(&image->vk)) {
      if (*mem && (*mem)->ahb_stride) {
         image->planes[0].physical_extent.width = (*mem)->ahb_stride;
         pvr_image_setup_mip_levels(image);
      }
      return VK_SUCCESS;
   }

   assert(vk_image_is_android_native_buffer_alias(&image->vk));
   const VkNativeBufferANDROID *anb =
      vk_find_struct_const(info->pNext, NATIVE_BUFFER_ANDROID);
   assert(anb && image->vk.android_deferred_create_info);
   VkResult result =
      pvr_android_anb_image_init(device,
                                 image,
                                 image->vk.android_deferred_create_info,
                                 anb);
   if (result != VK_SUCCESS)
      return result;

   result = vk_android_import_anb_memory(&device->vk,
                                         &image->vk,
                                         anb,
                                         &image->anb_alloc);
   if (result != VK_SUCCESS)
      return result;

   *mem = pvr_device_memory_from_handle(image->vk.anb_memory);
   *offset = 0;
   return VK_SUCCESS;
}

static VkResult pvr_get_ahb_stride(const struct pvr_device *device,
                                   const struct pvr_image *image,
                                   struct AHardwareBuffer *ahb,
                                   uint32_t *stride)
{
   VkImageDrmFormatModifierExplicitCreateInfoEXT mod;
   VkSubresourceLayout layout;
   VkResult result = vk_android_get_ahb_layout(ahb, &mod, &layout, 1);
   if (result != VK_SUCCESS)
      return result;

   result = pvr_validate_gralloc_layout(device,
                                        image->vk.format,
                                        image->vk.extent,
                                        image->vk.array_layers,
                                        &mod);
   if (result != VK_SUCCESS)
      return result;

   *stride = layout.rowPitch / vk_format_get_blocksize(image->vk.format);
   return VK_SUCCESS;
}

VkResult pvr_android_import_ahb(struct pvr_device *device,
                                struct pvr_device_memory *mem,
                                const VkMemoryAllocateInfo *info,
                                VkDeviceSize aligned_alloc_size)
{
   struct AHardwareBuffer *ahb = mem->vk.ahardware_buffer;
   const native_handle_t *handle = AHardwareBuffer_getNativeHandle(ahb);
   if (!handle || handle->numFds < 1 || handle->data[0] < 0)
      return vk_error(device, VK_ERROR_INVALID_EXTERNAL_HANDLE);

   const VkMemoryDedicatedAllocateInfo *dedicated =
      vk_find_struct_const(info->pNext, MEMORY_DEDICATED_ALLOCATE_INFO);
   if (dedicated && dedicated->image) {
      VK_FROM_HANDLE(pvr_image, image, dedicated->image);
      VkResult result =
         pvr_get_ahb_stride(device, image, ahb, &mem->ahb_stride);
      if (result != VK_SUCCESS)
         return result;
   }

   /* The AHB retains ownership of its fd. */
   return pvr_device_memory_import_fd(device,
                                      mem,
                                      handle->data[0],
                                      aligned_alloc_size);
}
