/*
 * Copyright © 2026 NVIDIA Corporation.
 * SPDX-License-Identifier: MIT
 */

#include "nvkmd_nova.h"

#include "nvtypes.h"
#include "cl902d.h"

#include "util/cache_ops.h"
#include "util/drm_is_nova.h"
#include "util/os_misc.h"
#include "util/u_memory.h"
#include "vk_log.h"

#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <xf86drm.h>

static int
nova_info(int fd, uint32_t id, void *data, uint32_t size)
{
   struct drm_nova_info args = {
      .id = id,
      .size = size,
      .data = (uintptr_t)data,
   };
   int ret = drmIoctl(fd, DRM_IOCTL_NOVA_INFO, &args);
   if (ret != 0)
      return ret;

   if (args.size < size)
      return -1;

   return 0;
}

static VkResult
nova_query_dev_info(int fd, struct nv_device_info *info)
{
   struct drm_nova_info_gpu gpu = { 0 };
   if (nova_info(fd, DRM_NOVA_INFO_GPU, &gpu, sizeof(gpu)))
      return VK_ERROR_INITIALIZATION_FAILED;

   const struct nv_device_info_chip *chip =
      nv_device_info_chip_for_nova_chipid(gpu.chipid);
   if (chip == NULL)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   info->chipset = gpu.chipid;
   info->sm = chip->sm;
   info->cls_eng3d = chip->cls_eng3d;
   info->cls_compute = chip->cls_compute;
   info->cls_copy = chip->cls_copy;
   info->cls_m2mf = chip->cls_m2mf;
   info->cls_eng2d = FERMI_TWOD_A;
   info->vram_size_B = gpu.vram_size;
   info->bar_size_B = gpu.vram_bar_size;

   STATIC_ASSERT(sizeof(info->device_name) >= sizeof(gpu.gpu_name));
   memcpy(info->device_name, gpu.gpu_name, sizeof(gpu.gpu_name));

   strncpy(info->chipset_name, (const char *)gpu.gpu_short_name,
           sizeof(info->chipset_name) - 1);
   info->chipset_name[sizeof(info->chipset_name) - 1] = '\0';

   return VK_SUCCESS;
}

VkResult
nvkmd_nova_try_create_pdev(struct _drmDevice *drm_device,
                           struct vk_object_base *log_obj,
                           enum nvk_debug debug_flags,
                           struct nvkmd_pdev **pdev_out)
{
   if (!(drm_device->available_nodes & (1 << DRM_NODE_RENDER)))
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   /* Nova exposes GPUs as devices on an auxiliary bus it creates on top of
    * the backing PCI device. So obtain PCI bus/device info from the (parent)
    * PCI device. */
   drmPciBusInfoPtr pci_bus;
   drmPciDeviceInfoPtr pci_dev;
   switch (drm_device->bustype) {

   /* Don't fail building if libdrm doesn't support auxbus. Support for auxbus
    * in libdrm is still under review.
    */
#ifdef DRM_BUS_AUXILIARY
   case DRM_BUS_AUXILIARY:
      pci_bus = &drm_device->businfo.aux->parent;
      pci_dev = drm_device->deviceinfo.aux;
      break;
#endif
   default:
      return VK_ERROR_INCOMPATIBLE_DRIVER;
   }

   if (pci_dev->vendor_id != NVIDIA_VENDOR_ID)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   const char *gpu_node_path = drm_device->nodes[DRM_NODE_RENDER];

   int fd = open(gpu_node_path, O_RDWR | O_CLOEXEC);
   if (fd < 0)
      return vk_errorf(log_obj, VK_ERROR_INITIALIZATION_FAILED,
                       "open(%s) failed: %m", gpu_node_path);

   if (!drm_fd_is_nova(fd)) {
      close(fd);
      return VK_ERROR_INCOMPATIBLE_DRIVER;
   }

   struct stat st;
   if (stat(gpu_node_path, &st)) {
      close(fd);
      return vk_errorf(log_obj, VK_ERROR_INITIALIZATION_FAILED,
                       "stat(%s) failed: %m", gpu_node_path);
   }
   const dev_t gpu_node_dev = st.st_rdev;

   struct nvkmd_nova_pdev *pdev = CALLOC_STRUCT(nvkmd_nova_pdev);
   if (pdev == NULL) {
      close(fd);
      return vk_error(log_obj, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   pdev->base.ops = &nvkmd_nova_pdev_ops;
   pdev->base.debug_flags = debug_flags;
   pdev->gpu_fd = fd;
   pdev->primary_fd = -1;

   struct nv_device_info *info = &pdev->base.dev_info;
   info->type = NV_DEVICE_TYPE_DIS;
   info->device_id = pci_dev->device_id;
   info->pci.domain = pci_bus->domain;
   info->pci.bus = pci_bus->bus;
   info->pci.dev = pci_bus->dev;
   info->pci.func = pci_bus->func;
   info->pci.revision_id = pci_dev->revision_id;
   info->nc_atom_size_B = util_cache_granularity();

   /* Query the rest of the details from the driver */
   VkResult result = nova_query_dev_info(fd, info);
   if (result != VK_SUCCESS) {
      FREE(pdev);
      close(fd);
      if (result == VK_ERROR_INCOMPATIBLE_DRIVER)
         return result;
      return vk_errorf(log_obj, result, "nova_query_dev_info failed");
   }

   pdev->base.kmd_info = (struct nvkmd_info) {
      .has_dma_buf = false,
      .has_get_vram_used = false,
      .has_alloc_tiled = false,
      .has_map_fixed = false,
      .has_overmap = false,
      .has_compression = false,
   };

   uint64_t os_page_size;
   os_get_page_size(&os_page_size);
   assert(os_page_size <= UINT32_MAX);
   pdev->base.bind_align_B = os_page_size;

   pdev->base.drm.render_dev = gpu_node_dev;

   if ((drm_device->available_nodes & (1 << DRM_NODE_PRIMARY)) &&
              !stat(drm_device->nodes[DRM_NODE_PRIMARY], &st)) {
      pdev->base.drm.primary_dev = st.st_rdev;
   }

   pdev->syncobj_sync_type = vk_drm_syncobj_get_type(fd);
   pdev->sync_types[0] = &pdev->syncobj_sync_type;
   pdev->sync_types[1] = NULL;
   pdev->base.sync_types = pdev->sync_types;

   *pdev_out = &pdev->base;
   return VK_SUCCESS;
}

static void
nvkmd_nova_pdev_destroy(struct nvkmd_pdev *_pdev)
{
   struct nvkmd_nova_pdev *pdev = nvkmd_nova_pdev(_pdev);

   if (pdev->primary_fd >= 0)
      close(pdev->primary_fd);
   if (pdev->gpu_fd >= 0)
      close(pdev->gpu_fd);
   FREE(pdev);
}

static uint64_t
nvkmd_nova_pdev_get_vram_used(struct nvkmd_pdev *_pdev)
{
   return 0;
}

static int
nvkmd_nova_pdev_get_drm_primary_fd(struct nvkmd_pdev *_pdev)
{
   struct nvkmd_nova_pdev *pdev = nvkmd_nova_pdev(_pdev);

   if (pdev->primary_fd >= 0)
      return pdev->primary_fd;

   if (pdev->base.drm.primary_dev == 0)
      return -1;

   drmDevicePtr drm_device = NULL;
   int ret = drmGetDeviceFromDevId(pdev->base.drm.primary_dev, 0, &drm_device);
   if (ret != 0)
      return -1;

   int fd = open(drm_device->nodes[DRM_NODE_PRIMARY], O_RDWR | O_CLOEXEC);
   drmFreeDevice(&drm_device);

   pdev->primary_fd = fd;
   return pdev->primary_fd;
}

static VkResult
nvkmd_nova_create_dev(struct nvkmd_pdev *pdev,
                      struct vk_object_base *log_obj,
                      struct nvkmd_dev **dev_out)
{
   /* Nova does not support all the features required to actually instantiate
    * a device. Rather than add stub functions or crash on a NULL op return an
    * error so vkCreateDevice fails cleanly.
    */
   return vk_errorf(log_obj, VK_ERROR_FEATURE_NOT_PRESENT,
                    "nvkmd_nova_create_dev not yet implemented");
}

const struct nvkmd_pdev_ops nvkmd_nova_pdev_ops = {
   .destroy = nvkmd_nova_pdev_destroy,
   .get_vram_used = nvkmd_nova_pdev_get_vram_used,
   .get_drm_primary_fd = nvkmd_nova_pdev_get_drm_primary_fd,
   .create_dev = nvkmd_nova_create_dev,
};
