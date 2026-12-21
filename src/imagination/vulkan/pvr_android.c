/*
 * Copyright © 2026 BayLibre
 * SPDX-License-Identifier: MIT
 */

#include "pvr_android.h"
#include "pvr_device.h"
#include "pvr_image.h"
#include "pvr_physical_device.h"
#include "pvr_winsys.h"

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

VkResult pvr_android_image_init(struct pvr_device *device,
                                struct pvr_image *image,
                                const VkImageCreateInfo *pCreateInfo,
                                const VkAllocationCallbacks *pAllocator)
{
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
