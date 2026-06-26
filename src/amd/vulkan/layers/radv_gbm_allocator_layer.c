/*
 * Copyright © 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <unistd.h>

#include "c11/threads.h"
#include "gbm/main/gbm.h"
#include "radv_device.h"
#include "radv_device_memory.h"
#include "radv_entrypoints.h"
#include "vk_log.h"
#include "wsi_common.h"

static once_flag gbm_init_flag = ONCE_FLAG_INIT;

static struct {
   struct gbm_device *gbm;
   int gbm_fd;
   void *gbm_lib;
   struct gbm_device *(*create_device)(int fd);
   void (*device_destroy)(struct gbm_device *gbm);
   struct gbm_bo *(*bo_create)(struct gbm_device *gbm,
                               uint32_t width, uint32_t height,
                               uint32_t format, uint32_t flags);
   int (*bo_get_fd)(struct gbm_bo *bo);
   void (*bo_destroy)(struct gbm_bo *bo);
} layer_gbm = {.gbm_fd = -1};

static bool
load_gbm_funcs(void)
{
   if (layer_gbm.gbm_lib)
      return true;

   layer_gbm.gbm_lib = dlopen("libgbm.so.1", RTLD_LAZY | RTLD_LOCAL);
   if (!layer_gbm.gbm_lib)
      layer_gbm.gbm_lib = dlopen("libgbm.so", RTLD_LAZY | RTLD_LOCAL);
   if (!layer_gbm.gbm_lib) {
      fprintf(stderr, "GBM allocator layer: failed to load libgbm: %s\n", dlerror());
      return false;
   }

   layer_gbm.create_device = dlsym(layer_gbm.gbm_lib, "gbm_create_device");
   layer_gbm.device_destroy = dlsym(layer_gbm.gbm_lib, "gbm_device_destroy");
   layer_gbm.bo_create = dlsym(layer_gbm.gbm_lib, "gbm_bo_create");
   layer_gbm.bo_get_fd = dlsym(layer_gbm.gbm_lib, "gbm_bo_get_fd");
   layer_gbm.bo_destroy = dlsym(layer_gbm.gbm_lib, "gbm_bo_destroy");

   if (!layer_gbm.create_device || !layer_gbm.device_destroy ||
       !layer_gbm.bo_create || !layer_gbm.bo_get_fd || !layer_gbm.bo_destroy) {
      fprintf(stderr, "GBM allocator layer: failed to resolve GBM symbols\n");
      dlclose(layer_gbm.gbm_lib);
      layer_gbm.gbm_lib = NULL;
      return false;
   }

   return true;
}

static void
gbm_init_once(void)
{
   const char *device_name = getenv("WSI_FORCE_CROSS_DEVICE_BLIT");
   if (!device_name || !load_gbm_funcs())
      return;
   int fd = open(device_name, O_RDWR | O_CLOEXEC);
   if (fd < 0) {
      fprintf(stderr, "GBM allocator layer: failed to open %s: %s\n",
              device_name, strerror(errno));
      return;
   }
   layer_gbm.gbm = layer_gbm.create_device(fd);
   if (!layer_gbm.gbm) {
      close(fd);
      return;
   }
   layer_gbm.gbm_fd = fd;
   fprintf(stderr, "WSI: using cross-device blit gpu: %s\n", device_name);
}

static void
gbm_device_init(void)
{
   call_once(&gbm_init_flag, gbm_init_once);
}

static void
gbm_device_finish(void)
{
   if (layer_gbm.gbm) {
      layer_gbm.device_destroy(layer_gbm.gbm);
      layer_gbm.gbm = NULL;
   }
   if (layer_gbm.gbm_fd >= 0) {
      close(layer_gbm.gbm_fd);
      layer_gbm.gbm_fd = -1;
   }
   if (layer_gbm.gbm_lib) {
      dlclose(layer_gbm.gbm_lib);
      layer_gbm.gbm_lib = NULL;
   }
}

VKAPI_ATTR VkResult VKAPI_CALL
radv_gbm_allocator_AllocateMemory(VkDevice _device,
                                  const VkMemoryAllocateInfo *pAllocateInfo,
                                  const VkAllocationCallbacks *pAllocator,
                                  VkDeviceMemory *pMemory)
{
   VK_FROM_HANDLE(radv_device, device, _device);

   const struct wsi_memory_allocate_info *wsi_info =
      vk_find_struct_const(pAllocateInfo->pNext, WSI_MEMORY_ALLOCATE_INFO_MESA);

   gbm_device_init();
   if (!wsi_info || !layer_gbm.gbm)
      return radv_alloc_memory(device, pAllocateInfo, pAllocator, pMemory, false);

   uint64_t alloc_size = align64(pAllocateInfo->allocationSize, 4096);
   uint8_t pixel_bytes = 4;
   uint64_t width = (uint64_t)ceil(sqrt((alloc_size + pixel_bytes - 1) / pixel_bytes));
   uint64_t height = width;
   struct gbm_bo *bo = layer_gbm.bo_create(layer_gbm.gbm,
                                           width, height,
                                           GBM_FORMAT_ARGB8888,
                                           GBM_BO_USE_RENDERING | GBM_BO_USE_SCANOUT |
                                           GBM_BO_USE_LINEAR);
   if (!bo)
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;

   int fd = layer_gbm.bo_get_fd(bo);
   if (fd < 0) {
      layer_gbm.bo_destroy(bo);
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
   }

   const VkMemoryDedicatedAllocateInfo *dedicate_info =
      vk_find_struct_const(pAllocateInfo->pNext, MEMORY_DEDICATED_ALLOCATE_INFO);

   VkMemoryDedicatedAllocateInfo dedicated_copy;
   if (dedicate_info) {
      dedicated_copy = (VkMemoryDedicatedAllocateInfo){
         .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
         .pNext = NULL,
         .image = dedicate_info->image,
         .buffer = dedicate_info->buffer,
      };
   }

   VkImportMemoryFdInfoKHR import_info = {
      .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR,
      .pNext = dedicate_info ? &dedicated_copy : NULL,
      .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT,
      .fd = fd,
   };

   VkMemoryAllocateInfo alloc_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &import_info,
      .allocationSize = pAllocateInfo->allocationSize,
      .memoryTypeIndex = pAllocateInfo->memoryTypeIndex,
   };

   VkResult result = radv_alloc_memory(device, &alloc_info, pAllocator, pMemory, false);
   if (result != VK_SUCCESS) {
      close(fd);
      layer_gbm.bo_destroy(bo);
      return result;
   }

   VK_FROM_HANDLE(radv_device_memory, mem, *pMemory);
   mem->gbm_bo = bo;

   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
radv_gbm_allocator_FreeMemory(VkDevice _device,
                              VkDeviceMemory _mem,
                              const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(radv_device, device, _device);
   VK_FROM_HANDLE(radv_device_memory, mem, _mem);

   if (mem && mem->gbm_bo) {
      layer_gbm.bo_destroy(mem->gbm_bo);
      mem->gbm_bo = NULL;
   }

   radv_free_memory(device, pAllocator, mem);
}

VKAPI_ATTR void VKAPI_CALL
radv_gbm_allocator_DestroyDevice(VkDevice _device,
                                 const VkAllocationCallbacks *pAllocator)
{
   gbm_device_finish();
   radv_DestroyDevice(_device, pAllocator);
}
