/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */

#include "nvkmd_nvopen.h"

#include "nvidia/g_nv_name_released.h"
#include "util/cache_ops.h"
#include "util/os_misc.h"
#include "util/u_debug.h"
#include "vk_log.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xf86drm.h>

static const char *
nvopen_name_for_chip(uint32_t dev_id,
                   uint16_t subsystem_id,
                   uint16_t subsystem_vendor_id)
{
   const char *name = NULL;
   for (uint32_t i = 0; i < ARRAY_SIZE(sChipsReleased); i++) {
      const CHIPS_RELEASED *chip = &sChipsReleased[i];
      if (dev_id != chip->devID)
         continue;
      if (chip->subSystemID == 0 && chip->subSystemVendorID == 0) {
         name = chip->name;
         continue;
      }
      if (chip->subSystemID == subsystem_id &&
          chip->subSystemVendorID == subsystem_vendor_id)
         return chip->name;
   }
   return name;
}

static void
nvopen_format_chipset_name(uint16_t chipset, char out[16])
{
   if (chipset >= 0x1b0)
      snprintf(out, 16, "GB%03X", (unsigned)((chipset - 0x1b0) + 0x200));
   else if (chipset >= 0x190)
      snprintf(out, 16, "AD%03X", (unsigned)((chipset - 0x190) + 0x100));
   else if (chipset >= 0x170)
      snprintf(out, 16, "GA%03X", (unsigned)((chipset - 0x170) + 0x100));
   else if (chipset >= 0x160)
      snprintf(out, 16, "TU%03X", (unsigned)((chipset - 0x160) + 0x100));
   else
      snprintf(out, 16, "NV%03X", (unsigned)chipset);
}

static uint8_t
nvopen_sm_for_chipset(uint16_t chipset)
{
   if (chipset >= 0x1b0)
      return 120;
   else if (chipset >= 0x1a0)
      return 100;
   else if (chipset >= 0x190)
      return 89;
   else if (chipset >= 0x180)
      return 90;
   else if (chipset == 0x17b)
      return 87;
   else if (chipset >= 0x172)
      return 86;
   else if (chipset >= 0x170)
      return 80;
   else if (chipset >= 0x160)
      return 75;
   return 0;
}

static uint8_t
nvopen_max_warps_per_mp(uint8_t sm)
{
   switch (sm) {
   case 75:
      return 32;
   case 86:
   case 87:
   case 89:
   case 120:
      return 48;
   default:
      return 64;
   }
}

static uint8_t
nvopen_max_blocks_per_mp(uint8_t sm)
{
   switch (sm) {
   case 75:
   case 86:
   case 87:
      return 16;
   case 89:
   case 110:
   case 120:
      return 24;
   default:
      return 32;
   }
}

static void
nvopen_init_shared_mem_sizes(struct nv_device_info *info)
{
   if (info->sm >= 80) {
      const uint16_t ampere_shared_mem[10] =
         { 0, 8, 16, 32, 64, 100, 132, 164, 196, 228 };

      if (info->sm >= 120)
         info->sm_smem_size_count = 6;
      else if (info->sm >= 90)
         info->sm_smem_size_count = 10;
      else if (info->sm == 80 || info->sm == 87)
         info->sm_smem_size_count = 8;
      else
         info->sm_smem_size_count = 6;

      typed_memcpy(info->sm_smem_sizes_kB, ampere_shared_mem,
                   info->sm_smem_size_count);
   } else {
      info->sm_smem_sizes_kB[0] = 32;
      info->sm_smem_sizes_kB[1] = 64;
      info->sm_smem_size_count = 2;
   }
   info->max_smem_per_wg_kB =
      info->sm_smem_sizes_kB[info->sm_smem_size_count - 1];
}

VkResult
nvkmd_nvopen_try_create_pdev(struct _drmDevice *drm_device,
                           struct vk_object_base *log_obj,
                           enum nvk_debug debug_flags,
                           struct nvkmd_pdev **pdev_out)
{
   if (!(drm_device->available_nodes & (1 << DRM_NODE_RENDER)))
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   if (drm_device->bustype != DRM_BUS_PCI ||
       drm_device->deviceinfo.pci->vendor_id != NVIDIA_VENDOR_ID)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   const char *render_path = drm_device->nodes[DRM_NODE_RENDER];
   struct nvopen_pdev *rpdev = NULL;
   struct nvopen_gpu_props props = {0};
   int err = nvopen_pdev_probe(render_path, &rpdev, &props);
   if (err != 0)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   /* GSP / nvidia-open supports Turing (SM75) and newer GPUs */
   uint8_t sm = nvopen_sm_for_chipset(props.chipset);
   if (sm < 75) {
      nvopen_pdev_destroy(rpdev);
      return VK_ERROR_INCOMPATIBLE_DRIVER;
   }

   struct stat st;
   if (stat(render_path, &st) != 0) {
      nvopen_pdev_destroy(rpdev);
      return vk_errorf(log_obj, VK_ERROR_INITIALIZATION_FAILED,
                       "stat() failed on %s: %m", render_path);
   }
   const dev_t render_dev = st.st_rdev;

   int sync_probe_fd = open(render_path, O_RDWR | O_CLOEXEC);
   if (sync_probe_fd < 0) {
      nvopen_pdev_destroy(rpdev);
      return vk_errorf(log_obj, VK_ERROR_INITIALIZATION_FAILED,
                       "open() failed on %s: %m", render_path);
   }

   struct nvkmd_nvopen_pdev *pdev = CALLOC_STRUCT(nvkmd_nvopen_pdev);
   if (!pdev) {
      close(sync_probe_fd);
      nvopen_pdev_destroy(rpdev);
      return vk_error(log_obj, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   struct nv_device_info info = {
      .type = NV_DEVICE_TYPE_DIS,
      .device_id = drm_device->deviceinfo.pci->device_id,
      .chipset = props.chipset,
      .pci = {
         .domain = drm_device->businfo.pci->domain,
         .bus = drm_device->businfo.pci->bus,
         .dev = drm_device->businfo.pci->dev,
         .func = drm_device->businfo.pci->func,
         .revision_id = drm_device->deviceinfo.pci->revision_id,
      },
      .sm = sm,
      .gpc_count = props.gpc_count,
      .tpc_count = props.tpc_count,
      .mp_per_tpc = (props.chipset == 0x130 || props.chipset >= 0x140) ? 2 : 1,
      .max_warps_per_mp = nvopen_max_warps_per_mp(sm),
      .max_blocks_per_mp = nvopen_max_blocks_per_mp(sm),
      .has_transfer_queue = props.has_transfer_queue,
      .has_video = false,
      .nc_atom_size_B = util_cache_granularity(),
      .cls_copy = props.cls_copy,
      .cls_eng2d = props.cls_eng2d,
      .cls_eng3d = props.cls_eng3d,
      .cls_m2mf = props.cls_m2mf,
      .cls_compute = props.cls_compute,
      .cls_gpfifo = props.cls_gpfifo,
      .cls_vdec = 0,
      .vram_size_B = props.vram_size_B,
      .bar_size_B = props.bar1_size_B,
      .has_zcull_info = props.has_zcull_info,
   };

   if (props.has_zcull_info) {
      STATIC_ASSERT(sizeof(info.zcull_info) == sizeof(props.zcull_info));
      memcpy(&info.zcull_info, &props.zcull_info, sizeof(info.zcull_info));
   }

   nvopen_format_chipset_name(props.chipset, info.chipset_name);
   const char *mkt_name = nvopen_name_for_chip(drm_device->deviceinfo.pci->device_id,
                                             drm_device->deviceinfo.pci->subdevice_id,
                                             drm_device->deviceinfo.pci->subvendor_id);
   if (mkt_name)
      snprintf(info.device_name, sizeof(info.device_name), "%s", mkt_name);
   else
      snprintf(info.device_name, sizeof(info.device_name), "NVIDIA %s", info.chipset_name);

   nvopen_init_shared_mem_sizes(&info);

   uint64_t os_page_size = 4096;
   os_get_page_size(&os_page_size);

   const bool use_compr =
      debug_get_bool_option("NVK_NVOPEN_COMPRESSION",
                            props.cls_eng3d >= 0xc597 /* TURING_A */);

   pdev->base.ops = &nvkmd_nvopen_pdev_ops;
   pdev->base.debug_flags = debug_flags;
   pdev->base.dev_info = info;
   pdev->base.kmd_info = (struct nvkmd_info) {
      .has_dma_buf = true,
      .has_get_vram_used = true,
      .has_alloc_tiled = true,
      .has_map_fixed = true,
      .has_overmap = true,
      .has_compression = use_compr,
   };
   pdev->base.bind_align_B = (uint32_t)os_page_size;
   pdev->base.drm.render_dev = render_dev;
   if ((drm_device->available_nodes & (1 << DRM_NODE_PRIMARY)) &&
       stat(drm_device->nodes[DRM_NODE_PRIMARY], &st) == 0)
      pdev->base.drm.primary_dev = st.st_rdev;

   pdev->rpdev = rpdev;
   pdev->gpu_props = props;
   pdev->primary_fd = -1;

   pdev->syncobj_sync_type = vk_drm_syncobj_get_type(sync_probe_fd);
   close(sync_probe_fd);

   pdev->sync_types[0] = &pdev->syncobj_sync_type;
   pdev->sync_types[1] = NULL;
   pdev->base.sync_types = pdev->sync_types;

   *pdev_out = &pdev->base;
   return VK_SUCCESS;
}

static void
nvkmd_nvopen_pdev_destroy(struct nvkmd_pdev *_pdev)
{
   struct nvkmd_nvopen_pdev *pdev = nvkmd_nvopen_pdev(_pdev);

   if (pdev->primary_fd >= 0)
      close(pdev->primary_fd);
   nvopen_pdev_destroy(pdev->rpdev);
   FREE(pdev);
}

static uint64_t
nvkmd_nvopen_pdev_get_vram_used(struct nvkmd_pdev *_pdev)
{
   struct nvkmd_nvopen_pdev *pdev = nvkmd_nvopen_pdev(_pdev);
   return nvopen_pdev_get_vram_used(pdev->rpdev);
}

static int
nvkmd_nvopen_pdev_get_drm_primary_fd(struct nvkmd_pdev *_pdev)
{
   struct nvkmd_nvopen_pdev *pdev = nvkmd_nvopen_pdev(_pdev);

   if (pdev->primary_fd >= 0)
      return pdev->primary_fd;
   if (pdev->base.drm.primary_dev == 0)
      return -1;

   drmDevicePtr drm_device = NULL;
   if (drmGetDeviceFromDevId(pdev->base.drm.primary_dev, 0, &drm_device) != 0)
      return -1;

   int fd = open(drm_device->nodes[DRM_NODE_PRIMARY], O_RDWR | O_CLOEXEC);
   drmFreeDevice(&drm_device);
   pdev->primary_fd = fd;
   return pdev->primary_fd;
}

const struct nvkmd_pdev_ops nvkmd_nvopen_pdev_ops = {
   .destroy = nvkmd_nvopen_pdev_destroy,
   .get_vram_used = nvkmd_nvopen_pdev_get_vram_used,
   .get_drm_primary_fd = nvkmd_nvopen_pdev_get_drm_primary_fd,
   .create_dev = nvkmd_nvopen_create_dev,
};
