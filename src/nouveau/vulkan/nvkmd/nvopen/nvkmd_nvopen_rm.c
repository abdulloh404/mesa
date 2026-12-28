/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 *
 * Isolated NVIDIA Open Kernel Module (GSP / RM) + nvidia-drm backend wrapper.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "nvkmd_nvopen_rm.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/sync_file.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <xf86drm.h>

#define NV_LINUX
#include "nvtypes.h"
#include "nvos.h"
#include "nv_escape.h"
#include "nv-ioctl.h"
#include "nv-unix-nvos-params-wrappers.h"
#include "nv_drm_common_ioctl.h"
#include "nvkms-kapi-private.h"
#include "alloc/alloc_channel.h"

#include "class/cl0002.h"
#include "class/cl0071.h"
#include "class/cl0080.h"
#include "class/cl00da.h"
#include "class/cl2080.h"
#include "class/cl50a0.h"
#include "class/cl9067.h"
#include "class/cl90f1.h"
#include "class/cla06c.h"
#include "class/clb0b5sw.h"
#include "class/clc361.h"
#include "class/clc661.h"

/* Hardware GPFIFO class definitions from src/nouveau/headers/nvidia/classes/ */
#include "clc46f.h"
#include "clc56f.h"
#include "clc86f.h"
#include "clc96f.h"
#include "clca6f.h"

#include "ctrl/ctrl0000/ctrl0000gpu.h"
#include "ctrl/ctrl0000/ctrl0000unix.h"
#include "ctrl/ctrl0080/ctrl0080fifo.h"
#include "ctrl/ctrl0080/ctrl0080gpu.h"
#include "ctrl/ctrl00da.h"
#include "ctrl/ctrl2080/ctrl2080fb.h"
#include "ctrl/ctrl2080/ctrl2080gpu.h"
#include "ctrl/ctrl2080/ctrl2080gr.h"
#include "ctrl/ctrl2080/ctrl2080mc.h"
#include "ctrl/ctrl2080/ctrl2080tmr.h"
#include "ctrl/ctrla06c.h"
#include "ctrl/ctrlc36f.h"

#define NVOPEN_OWNER_TAG 0x4e564b52u /* 'NVKR' */

/* Known max class IDs supported by Mesa NVK */
#define NVOPEN_MAX_KNOWN_3D_CLASS      0xce97u /* BLACKWELL_B */
#define NVOPEN_MAX_KNOWN_COMPUTE_CLASS 0xcec0u /* BLACKWELL_COMPUTE_B */
#define NVOPEN_MAX_KNOWN_COPY_CLASS    0xcab5u /* BLACKWELL_DMA_COPY_B */
#define NVOPEN_MAX_KNOWN_I2M_CLASS     0xcd40u /* BLACKWELL_INLINE_TO_MEMORY_A */
#define NVOPEN_MAX_KNOWN_2D_CLASS      0x902du /* FERMI_TWOD_A */

#define NVOPEN_GPFIFO_ENTRIES   8192u
#define NVOPEN_GPFIFO_MASK      (NVOPEN_GPFIFO_ENTRIES - 1u)
#define NVOPEN_CTRL_PB_DWORDS   131072u
#define NVOPEN_CTRL_PB_BYTES    (NVOPEN_CTRL_PB_DWORDS * 4u)
#define NVOPEN_RING_ALLOC_B     (128u * 1024u + NVOPEN_CTRL_PB_BYTES)
#define NVOPEN_TRACK_SLOTS      2048u
#define NVOPEN_MAX_ACTIVE_CHANS 32u

struct nvopen_va_span {
   uint64_t lo;
   uint64_t hi;
};

struct nvopen_va_tracker {
   uint32_t va_handle;
   uint32_t count;
   uint32_t cap;
   struct nvopen_va_span *spans;
};

struct nvopen_pdev {
   char render_path[128];
   char dev_path[64];
   int ctl_fd;
   int dev_fd;
   int drm_fd;
   NvHandle hClient;
   NvHandle hDevice;
   NvHandle hSubDev;

   uint32_t gr_engine;
   uint32_t ce_engine;
   uint32_t gr_ce_runq0;

   struct nvopen_gpu_props props;
};

struct nvopen_dev {
   struct nvopen_pdev *pdev;
   int drm_fd;
   int ctl_fd;
   int dev_fd;

   NvHandle hClient;
   NvHandle hDevice;
   NvHandle hSubDev;
   NvHandle hVASpace;

   NvHandle hUserModeBar1;
   void *usermode_bar1;
   NvHandle hUserModeMmio;
   const volatile uint8_t *usermode_mmio;

   atomic_uint next_handle;

   pthread_mutex_t internal_va_mtx;
   uint64_t internal_va_next;
   uint64_t internal_va_end;

   pthread_mutex_t va_map_mtx;
   uint32_t va_tracker_cap;
   uint32_t va_tracker_used;
   struct nvopen_va_tracker *va_trackers;

   pthread_mutex_t chan_list_mtx;
   uint32_t active_chan_count;
   struct nvopen_chan *active_chans[NVOPEN_MAX_ACTIVE_CHANS];
};

struct nvopen_bo {
   struct nvopen_dev *dev;
   struct nvopen_bo_info info;
   pthread_mutex_t gem_mtx;
   int imported_dmabuf_fd;
   bool owns_rm;
   bool owns_gem;
};

struct nvopen_inflight {
   uint64_t sig_seq;
   uint32_t gp_start;
   uint32_t pb_dw_start;
};

struct nvopen_chan {
   struct nvopen_dev *dev;

   NvHandle hTSG;
   NvHandle hErrMem;
   NvHandle hErrVA;
   NvHandle hErrCtx;
   void *err_cpu;

   NvHandle hZcullMem;
   NvHandle hZcullVA;

   NvHandle hShare;
   NvHandle hUserd;
   NvHandle hChan;

   NvHandle hRingVA;
   NvHandle hRingMem;
   uint8_t *ring_cpu;
   uint64_t ring_va;

   NvHandle hSemMem;
   uint8_t *sem_cpu;
   uint64_t sem_va;
   NvHandle hSemSurf;
   bool semsurf_bound;

   uint32_t sig_fctx_handle;
   uint32_t wait_fctx_handle;
   uint32_t sync_syncobj;
   uint32_t semsurf_stride;

   volatile uint32_t *userd_cpu;
   uint32_t work_submit_token;

   uint32_t *gpfifo;
   uint32_t *ctrl_pb;
   uint64_t ctrl_pb_va;

   uint32_t gp_put;
   uint32_t pb_dw_put;
   uint32_t ext_base_hi;
   uint64_t sig_seq;
   uint64_t wait_seq;

   struct nvopen_inflight inflight[NVOPEN_TRACK_SLOTS];
   uint32_t inflight_head;
   uint32_t inflight_tail;

   pthread_mutex_t mtx;
};

static int
nv_ioctl(int fd, uint32_t nr, void *arg, size_t size)
{
   int ret;
   if (size <= 4096 && size < (1u << 13)) {
      unsigned long cmd = _IOC(_IOC_READ | _IOC_WRITE, NV_IOCTL_MAGIC, nr, size);
      do {
         ret = ioctl(fd, cmd, arg);
      } while (ret < 0 && (errno == EINTR || errno == EAGAIN));
      return ret;
   }

   nv_ioctl_xfer_t xfer = {
      .cmd = nr,
      .size = (uint32_t)size,
      .ptr = (NvP64)(uintptr_t)arg,
   };
   unsigned long cmd = _IOC(_IOC_READ | _IOC_WRITE, NV_IOCTL_MAGIC,
                            NV_ESC_IOCTL_XFER_CMD, sizeof(xfer));
   do {
      ret = ioctl(fd, cmd, &xfer);
   } while (ret < 0 && (errno == EINTR || errno == EAGAIN));
   return ret;
}

static int
drm_ioctl_retry(int fd, unsigned long request, void *arg)
{
   int ret;
   do {
      ret = ioctl(fd, request, arg);
   } while (ret < 0 && (errno == EINTR || errno == EAGAIN));
   return ret;
}

static int
rm_status_to_errno(uint32_t st)
{
   switch (st) {
   case NV_OK:
      return 0;
   case NV_ERR_NO_MEMORY:
   case NV_ERR_INSUFFICIENT_RESOURCES:
      return -ENOMEM;
   case NV_ERR_GPU_IS_LOST:
   case NV_ERR_RESET_REQUIRED:
      return -ENODEV;
   case NV_ERR_BUSY_RETRY:
   case NV_ERR_NOT_READY:
      return -EBUSY;
   case NV_ERR_NOT_SUPPORTED:
      return -ENOSYS;
   case NV_ERR_INSUFFICIENT_PERMISSIONS:
      return -EACCES;
   default:
      return -EINVAL;
   }
}

static uint32_t
rm_alloc(int ctl_fd, NvHandle hRoot, NvHandle hParent, NvHandle *phObject,
         NvU32 hClass, void *params, uint32_t params_size)
{
   NVOS64_PARAMETERS p = {
      .hRoot = hRoot,
      .hObjectParent = hParent,
      .hObjectNew = *phObject,
      .hClass = hClass,
      .pAllocParms = (NvP64)(uintptr_t)params,
      .paramsSize = params_size,
   };
   if (nv_ioctl(ctl_fd, NV_ESC_RM_ALLOC, &p, sizeof(p)) < 0)
      return NV_ERR_OPERATING_SYSTEM;
   *phObject = p.hObjectNew;
   return p.status;
}

static uint32_t
rm_free(int ctl_fd, NvHandle hRoot, NvHandle hParent, NvHandle hObject)
{
   if (!hObject)
      return NV_OK;
   NVOS00_PARAMETERS p = {
      .hRoot = hRoot,
      .hObjectParent = hParent,
      .hObjectOld = hObject,
   };
   if (nv_ioctl(ctl_fd, NV_ESC_RM_FREE, &p, sizeof(p)) < 0)
      return NV_ERR_OPERATING_SYSTEM;
   return p.status;
}

static uint32_t
rm_control(int ctl_fd, NvHandle hClient, NvHandle hObject, NvU32 cmd,
           void *params, NvU32 params_size)
{
   NVOS54_PARAMETERS p = {
      .hClient = hClient,
      .hObject = hObject,
      .cmd = cmd,
      .params = (NvP64)(uintptr_t)params,
      .paramsSize = params_size,
   };
   if (nv_ioctl(ctl_fd, NV_ESC_RM_CONTROL, &p, sizeof(p)) < 0)
      return NV_ERR_OPERATING_SYSTEM;
   return p.status;
}

static uint32_t
rm_vid_heap(int ctl_fd, NVOS32_PARAMETERS *p)
{
   if (nv_ioctl(ctl_fd, NV_ESC_RM_VID_HEAP_CONTROL, p, sizeof(*p)) < 0)
      return NV_ERR_OPERATING_SYSTEM;
   return p->status;
}

static void *
rm_map_cpu(int ctl_fd, const char *node_path, NvHandle hClient, NvHandle hDevice,
           NvHandle hMemory, uint64_t offset, uint64_t length, int prot)
{
   int mfd = open(node_path, O_RDWR | O_CLOEXEC);
   if (mfd < 0)
      return NULL;

   uint32_t flags = 0;
   if (!(prot & PROT_WRITE))
      flags = DRF_DEF(OS33, _FLAGS, _ACCESS, _READ_ONLY);

   nv_ioctl_nvos33_parameters_with_fd p = {
      .params = {
         .hClient = hClient,
         .hDevice = hDevice,
         .hMemory = hMemory,
         .offset = offset,
         .length = length,
         .flags = flags,
      },
      .fd = mfd,
   };
   if (nv_ioctl(ctl_fd, NV_ESC_RM_MAP_MEMORY, &p, sizeof(p)) < 0 ||
       p.params.status != NV_OK) {
      close(mfd);
      return NULL;
   }
   void *ptr = mmap(NULL, length, prot, MAP_SHARED, mfd, 0);
   close(mfd);
   return ptr == MAP_FAILED ? NULL : ptr;
}

static void
rm_unmap_cpu(int ctl_fd, NvHandle hClient, NvHandle hDevice, NvHandle hMemory,
             void *ptr, uint64_t length)
{
   if (!ptr)
      return;
   munmap(ptr, length);
   NVOS34_PARAMETERS p = {
      .hClient = hClient,
      .hDevice = hDevice,
      .hMemory = hMemory,
      .pLinearAddress = (NvP64)(uintptr_t)ptr,
   };
   nv_ioctl(ctl_fd, NV_ESC_RM_UNMAP_MEMORY, &p, sizeof(p));
}

static uint32_t
rm_map_gpu(int ctl_fd, NvHandle hClient, NvHandle hDevice, NvHandle hDma,
           NvHandle hMemory, uint64_t offset, uint64_t length, uint32_t flags,
           uint32_t kind_override, uint64_t *io_va)
{
   NVOS46_PARAMETERS p = {
      .hClient = hClient,
      .hDevice = hDevice,
      .hDma = hDma,
      .hMemory = hMemory,
      .offset = offset,
      .length = length,
      .flags = flags,
      .kindOverride = kind_override,
      .dmaOffset = *io_va,
   };
   if (nv_ioctl(ctl_fd, NV_ESC_RM_MAP_MEMORY_DMA, &p, sizeof(p)) < 0)
      return NV_ERR_OPERATING_SYSTEM;
   *io_va = p.dmaOffset;
   return p.status;
}

static uint32_t
rm_unmap_gpu(int ctl_fd, NvHandle hClient, NvHandle hDevice, NvHandle hDma,
             NvHandle hMemory, uint64_t va_addr, uint64_t size_B)
{
   NVOS47_PARAMETERS p = {
      .hClient = hClient,
      .hDevice = hDevice,
      .hDma = hDma,
      .hMemory = hMemory,
      .dmaOffset = va_addr,
      .size = size_B,
   };
   if (nv_ioctl(ctl_fd, NV_ESC_RM_UNMAP_MEMORY_DMA, &p, sizeof(p)) < 0)
      return NV_ERR_OPERATING_SYSTEM;
   return p.status;
}

static inline NvHandle
alloc_handle(struct nvopen_dev *dev)
{
   return 0x56000000u + atomic_fetch_add_explicit(&dev->next_handle, 1u, memory_order_relaxed);
}

static int
open_and_check_ctl(void)
{
   int ctl_fd = open("/dev/nvidiactl", O_RDWR | O_CLOEXEC);
   if (ctl_fd < 0)
      return -errno;

   nv_ioctl_rm_api_version_t ver = {
      .cmd = NV_RM_API_VERSION_CMD_RELAXED,
   };
   FILE *vf = fopen("/sys/module/nvidia/version", "r");
   if (vf) {
      if (fgets(ver.versionString, sizeof(ver.versionString), vf)) {
         size_t l = strlen(ver.versionString);
         while (l > 0 && (ver.versionString[l - 1] == '\n' || ver.versionString[l - 1] == '\r'))
            ver.versionString[--l] = '\0';
      }
      fclose(vf);
   }
   if (ver.versionString[0] == '\0')
      snprintf(ver.versionString, sizeof(ver.versionString), "620.85.02");

   if (nv_ioctl(ctl_fd, NV_ESC_CHECK_VERSION_STR, &ver, sizeof(ver)) < 0) {
      int err = -errno;
      close(ctl_fd);
      return err;
   }
   return ctl_fd;
}

int
nvopen_pdev_probe(const char *render_path,
                struct nvopen_pdev **pdev_out,
                struct nvopen_gpu_props *props_out)
{
   if (!render_path)
      return -EINVAL;

   int drm_fd = open(render_path, O_RDWR | O_CLOEXEC);
   if (drm_fd < 0)
      return -errno;

   drmVersionPtr dver = drmGetVersion(drm_fd);
   if (!dver) {
      close(drm_fd);
      return -ENODEV;
   }
   bool is_nvidia_drm = (dver->name_len == 10 && strncmp(dver->name, "nvidia-drm", 10) == 0);
   drmFreeVersion(dver);
   if (!is_nvidia_drm) {
      close(drm_fd);
      return -ENODEV;
   }

   struct drm_nvidia_get_dev_info_params dev_info = {0};
   if (drm_ioctl_retry(drm_fd, DRM_IOCTL_NVIDIA_GET_DEV_INFO, &dev_info) < 0) {
      int err = -errno;
      close(drm_fd);
      return err;
   }

   int ctl_fd = open_and_check_ctl();
   if (ctl_fd < 0) {
      close(drm_fd);
      return ctl_fd;
   }

   nv_ioctl_card_info_t cards[32];
   memset(cards, 0, sizeof(cards));
   if (nv_ioctl(ctl_fd, NV_ESC_CARD_INFO, cards, sizeof(cards)) < 0) {
      close(ctl_fd);
      close(drm_fd);
      return -ENODEV;
   }

   const nv_ioctl_card_info_t *matched = NULL;
   for (size_t i = 0; i < 32; i++) {
      if (cards[i].valid && cards[i].gpu_id == dev_info.gpu_id) {
         matched = &cards[i];
         break;
      }
   }
   if (!matched) {
      close(ctl_fd);
      close(drm_fd);
      return -ENODEV;
   }

   struct nvopen_pdev *pdev = calloc(1, sizeof(*pdev));
   if (!pdev) {
      close(ctl_fd);
      close(drm_fd);
      return -ENOMEM;
   }

   snprintf(pdev->render_path, sizeof(pdev->render_path), "%s", render_path);
   snprintf(pdev->dev_path, sizeof(pdev->dev_path), "/dev/nvidia%u", matched->minor_number);
   pdev->ctl_fd = ctl_fd;
   pdev->drm_fd = drm_fd;
   pdev->dev_fd = -1;

   NvHandle hClient = 0;
   if (rm_alloc(ctl_fd, 0, 0, &hClient, NV01_ROOT_CLIENT, NULL, 0) != NV_OK)
      goto fail;
   pdev->hClient = hClient;

   NV0000_CTRL_GPU_ATTACH_IDS_PARAMS attach = {0};
   attach.gpuIds[0] = dev_info.gpu_id;
   attach.gpuIds[1] = NV0000_CTRL_GPU_INVALID_ID;
   if (rm_control(ctl_fd, hClient, hClient, NV0000_CTRL_CMD_GPU_ATTACH_IDS,
                  &attach, sizeof(attach)) != NV_OK)
      goto fail;

   NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS id_info = { .gpuId = dev_info.gpu_id };
   if (rm_control(ctl_fd, hClient, hClient, NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2,
                  &id_info, sizeof(id_info)) != NV_OK)
      goto fail;

   pdev->dev_fd = open(pdev->dev_path, O_RDWR | O_CLOEXEC);
   if (pdev->dev_fd < 0)
      goto fail;
   nv_ioctl_register_fd_t reg_fd = { .ctl_fd = ctl_fd };
   if (nv_ioctl(pdev->dev_fd, NV_ESC_REGISTER_FD, &reg_fd, sizeof(reg_fd)) < 0)
      goto fail;

   pdev->hDevice = 0x55000001u;
   NV0080_ALLOC_PARAMETERS da = {
      .deviceId = id_info.deviceInstance,
      .hClientShare = hClient,
      .vaMode = NV_DEVICE_ALLOCATION_VAMODE_MULTIPLE_VASPACES,
   };
   if (rm_alloc(ctl_fd, hClient, hClient, &pdev->hDevice, NV01_DEVICE_0,
                &da, sizeof(da)) != NV_OK) {
      pdev->hDevice = 0;
      goto fail;
   }

   pdev->hSubDev = 0x55000002u;
   NV2080_ALLOC_PARAMETERS sa = { .subDeviceId = 0 };
   if (rm_alloc(ctl_fd, hClient, pdev->hDevice, &pdev->hSubDev, NV20_SUBDEVICE_0,
                &sa, sizeof(sa)) != NV_OK) {
      pdev->hSubDev = 0;
      goto fail;
   }

   NV2080_CTRL_MC_GET_ARCH_INFO_PARAMS arch = {0};
   if (rm_control(ctl_fd, hClient, pdev->hSubDev, NV2080_CTRL_CMD_MC_GET_ARCH_INFO,
                  &arch, sizeof(arch)) != NV_OK)
      goto fail;

   NV2080_CTRL_GR_GET_GPC_MASK_PARAMS gpc_mask = {0};
   uint32_t gpc_count = 0, tpc_count = 0;
   if (rm_control(ctl_fd, hClient, pdev->hSubDev, NV2080_CTRL_CMD_GR_GET_GPC_MASK,
                  &gpc_mask, sizeof(gpc_mask)) == NV_OK) {
      for (uint32_t g = 0; g < 32; g++) {
         if (gpc_mask.gpcMask & (1u << g)) {
            gpc_count++;
            NV2080_CTRL_GR_GET_TPC_MASK_PARAMS tpc_mask = { .gpcId = g };
            if (rm_control(ctl_fd, hClient, pdev->hSubDev, NV2080_CTRL_CMD_GR_GET_TPC_MASK,
                           &tpc_mask, sizeof(tpc_mask)) == NV_OK) {
               tpc_count += (uint32_t)__builtin_popcount(tpc_mask.tpcMask);
            }
         }
      }
   }
   if (gpc_count == 0 || tpc_count == 0)
      goto fail;

   NV2080_CTRL_FB_GET_INFO_V2_PARAMS fb_info = {
      .fbInfoListSize = 1,
      .fbInfoList = {
         { .index = NV2080_CTRL_FB_INFO_INDEX_RAM_SIZE },
      },
   };
   if (rm_control(ctl_fd, hClient, pdev->hSubDev, NV2080_CTRL_CMD_FB_GET_INFO_V2,
                  &fb_info, sizeof(fb_info)) != NV_OK)
      goto fail;

   NV0080_CTRL_GPU_GET_CLASSLIST_V2_PARAMS clv2 = {0};
   if (rm_control(ctl_fd, hClient, pdev->hDevice, NV0080_CTRL_CMD_GPU_GET_CLASSLIST_V2,
                  &clv2, sizeof(clv2)) != NV_OK)
      goto fail;

   const uint32_t gpfifo_order[] = {
      BLACKWELL_CHANNEL_GPFIFO_B,
      BLACKWELL_CHANNEL_GPFIFO_A,
      HOPPER_CHANNEL_GPFIFO_A,
      AMPERE_CHANNEL_GPFIFO_A,
      TURING_CHANNEL_GPFIFO_A,
   };
   uint16_t cls_gpfifo = 0;
   for (size_t k = 0; k < sizeof(gpfifo_order) / sizeof(gpfifo_order[0]) && !cls_gpfifo; k++) {
      for (uint32_t i = 0; i < clv2.numClasses; i++) {
         if (clv2.classList[i] == gpfifo_order[k]) {
            cls_gpfifo = (uint16_t)gpfifo_order[k];
            break;
         }
      }
   }

   uint16_t cls_usermode = 0;
   for (uint32_t i = 0; i < clv2.numClasses; i++) {
      if (clv2.classList[i] == HOPPER_USERMODE_A)
         cls_usermode = HOPPER_USERMODE_A;
      else if (clv2.classList[i] == VOLTA_USERMODE_A && !cls_usermode)
         cls_usermode = VOLTA_USERMODE_A;
   }
   if (!cls_gpfifo || !cls_usermode)
      goto fail;

   NV2080_CTRL_GPU_GET_ENGINES_V2_PARAMS engs = {0};
   if (rm_control(ctl_fd, hClient, pdev->hSubDev, NV2080_CTRL_CMD_GPU_GET_ENGINES_V2,
                  &engs, sizeof(engs)) != NV_OK)
      goto fail;

   pdev->gr_engine = NV2080_ENGINE_TYPE_GRAPHICS;
   uint16_t cls_3d = 0, cls_comp = 0, cls_copy = 0, cls_m2mf = 0, cls_2d = 0;
   for (uint32_t i = 0; i < engs.engineCount; i++) {
      uint32_t et = engs.engineList[i];
      uint32_t clist[64] = {0};
      NV2080_CTRL_GPU_GET_ENGINE_CLASSLIST_PARAMS cp = { .engineType = et };
      if (rm_control(ctl_fd, hClient, pdev->hSubDev,
                     NV2080_CTRL_CMD_GPU_GET_ENGINE_CLASSLIST, &cp, sizeof(cp)) != NV_OK)
         continue;
      if (cp.numClasses > 64)
         cp.numClasses = 64;
      cp.classList = (NvP64)(uintptr_t)clist;
      if (rm_control(ctl_fd, hClient, pdev->hSubDev,
                     NV2080_CTRL_CMD_GPU_GET_ENGINE_CLASSLIST, &cp, sizeof(cp)) != NV_OK)
         continue;
      for (uint32_t j = 0; j < cp.numClasses; j++) {
         uint32_t c = clist[j];
         if ((c & 0xff) == 0x97 && c <= NVOPEN_MAX_KNOWN_3D_CLASS && c > cls_3d)
            cls_3d = (uint16_t)c;
         if ((c & 0xff) == 0xc0 && c <= NVOPEN_MAX_KNOWN_COMPUTE_CLASS && c > cls_comp)
            cls_comp = (uint16_t)c;
         if ((c & 0xff) == 0xb5 && c <= NVOPEN_MAX_KNOWN_COPY_CLASS && c >= cls_copy) {
            cls_copy = (uint16_t)c;
            if (et >= NV2080_ENGINE_TYPE_COPY0 && et <= NV2080_ENGINE_TYPE_COPY9 && !pdev->ce_engine)
               pdev->ce_engine = et;
         }
         if ((c & 0xff) == 0x40 && c <= NVOPEN_MAX_KNOWN_I2M_CLASS && c > cls_m2mf)
            cls_m2mf = (uint16_t)c;
         if ((c & 0xff) == 0x2d && c <= NVOPEN_MAX_KNOWN_2D_CLASS && c > cls_2d)
            cls_2d = (uint16_t)c;
      }
   }
   if (!cls_3d || !cls_comp || !cls_copy || !cls_m2mf || !cls_2d)
      goto fail;

   NV2080_CTRL_GPU_GET_ENGINE_PARTNERLIST_PARAMS pl = {
      .engineType = pdev->gr_engine,
      .partnershipClassId = cls_gpfifo,
      .runqueue = 0,
   };
   if (rm_control(ctl_fd, hClient, pdev->hSubDev,
                  NV2080_CTRL_CMD_GPU_GET_ENGINE_PARTNERLIST, &pl, sizeof(pl)) == NV_OK) {
      for (uint32_t i = 0; i < pl.numPartners; i++) {
         if (pl.partnerList[i] >= NV2080_ENGINE_TYPE_COPY0 &&
             pl.partnerList[i] <= NV2080_ENGINE_TYPE_COPY9) {
            pdev->gr_ce_runq0 = pl.partnerList[i];
            break;
         }
      }
   }

   for (uint32_t i = 0; i < engs.engineCount; i++) {
      uint32_t et = engs.engineList[i];
      if (et >= NV2080_ENGINE_TYPE_COPY0 && et <= NV2080_ENGINE_TYPE_COPY9 &&
          et != pdev->gr_ce_runq0) {
         pdev->ce_engine = et;
         break;
      }
   }

   NV2080_CTRL_GR_GET_ZCULL_INFO_PARAMS zc = {0};
   bool has_zcull = (rm_control(ctl_fd, hClient, pdev->hSubDev,
                                NV2080_CTRL_CMD_GR_GET_ZCULL_INFO, &zc, sizeof(zc)) == NV_OK);

   pdev->props = (struct nvopen_gpu_props) {
      .gpu_id = dev_info.gpu_id,
      .device_instance = id_info.deviceInstance,
      .minor_num = matched->minor_number,
      .pci_device_id = matched->pci_info.device_id,
      .chipset = (uint16_t)(arch.architecture + arch.implementation),
      .gpc_count = (uint8_t)gpc_count,
      .tpc_count = (uint16_t)tpc_count,
      .vram_size_B = (uint64_t)fb_info.fbInfoList[0].data * 1024ULL,
      .bar1_size_B = matched->fb_size,
      .cls_eng3d = cls_3d,
      .cls_compute = cls_comp,
      .cls_copy = cls_copy,
      .cls_m2mf = cls_m2mf,
      .cls_eng2d = cls_2d,
      .cls_gpfifo = cls_gpfifo,
      .cls_usermode = cls_usermode,
      .generic_page_kind = dev_info.generic_page_kind ? dev_info.generic_page_kind : 0x06u,
      .supports_semsurf = dev_info.supports_semsurf != 0,
      .supports_sync_fd = dev_info.supports_sync_fd != 0,
      .has_transfer_queue = pdev->ce_engine != 0 && cls_3d >= 0xc597u,
      .has_zcull_info = has_zcull,
   };
   if (has_zcull) {
      pdev->props.zcull_info = (struct nvopen_zcull_info) {
         .width_align_pixels = zc.widthAlignPixels,
         .height_align_pixels = zc.heightAlignPixels,
         .pixel_squares_by_aliquots = zc.pixelSquaresByAliquots,
         .aliquot_total = zc.aliquotTotal,
         .zcull_region_byte_multiplier = zc.zcullRegionByteMultiplier,
         .zcull_region_header_size = zc.zcullRegionHeaderSize,
         .zcull_subregion_header_size = zc.zcullSubregionHeaderSize,
         .subregion_count = zc.subregionCount,
         .subregion_width_align_pixels = zc.subregionWidthAlignPixels,
         .subregion_height_align_pixels = zc.subregionHeightAlignPixels,
      };
   }

   if (!pdev->props.supports_semsurf || !pdev->props.supports_sync_fd)
      goto fail;

   *props_out = pdev->props;
   *pdev_out = pdev;
   return 0;

fail:
   nvopen_pdev_destroy(pdev);
   return -ENODEV;
}

void
nvopen_pdev_destroy(struct nvopen_pdev *pdev)
{
   if (!pdev)
      return;
   if (pdev->hClient)
      rm_free(pdev->ctl_fd, pdev->hClient, 0, pdev->hClient);
   if (pdev->dev_fd >= 0)
      close(pdev->dev_fd);
   if (pdev->ctl_fd >= 0)
      close(pdev->ctl_fd);
   if (pdev->drm_fd >= 0)
      close(pdev->drm_fd);
   free(pdev);
}

uint64_t
nvopen_pdev_get_vram_used(struct nvopen_pdev *pdev)
{
   NV2080_CTRL_FB_GET_INFO_V2_PARAMS fb = {
      .fbInfoListSize = 2,
      .fbInfoList = {
         { .index = NV2080_CTRL_FB_INFO_INDEX_RAM_SIZE },
         { .index = NV2080_CTRL_FB_INFO_INDEX_HEAP_FREE },
      },
   };
   if (rm_control(pdev->ctl_fd, pdev->hClient, pdev->hSubDev,
                  NV2080_CTRL_CMD_FB_GET_INFO_V2, &fb, sizeof(fb)) != NV_OK)
      return 1;
   uint64_t total_kB = fb.fbInfoList[0].data;
   uint64_t free_kB = fb.fbInfoList[1].data;
   uint64_t used_B = total_kB > free_kB ? (total_kB - free_kB) * 1024ULL : 4096ULL;
   return used_B ? used_B : 4096ULL;
}

int
nvopen_dev_create(struct nvopen_pdev *pdev,
                uint64_t internal_va_base,
                uint64_t internal_va_size,
                struct nvopen_dev **dev_out)
{
   struct nvopen_dev *dev = calloc(1, sizeof(*dev));
   if (!dev)
      return -ENOMEM;

   dev->pdev = pdev;
   dev->drm_fd = -1;
   dev->ctl_fd = -1;
   dev->dev_fd = -1;
   atomic_init(&dev->next_handle, 1u);
   pthread_mutex_init(&dev->internal_va_mtx, NULL);
   pthread_mutex_init(&dev->va_map_mtx, NULL);
   pthread_mutex_init(&dev->chan_list_mtx, NULL);
   dev->internal_va_next = internal_va_base;
   dev->internal_va_end = internal_va_base + internal_va_size;

   dev->drm_fd = open(pdev->render_path, O_RDWR | O_CLOEXEC);
   if (dev->drm_fd < 0)
      goto fail;

   dev->ctl_fd = open_and_check_ctl();
   if (dev->ctl_fd < 0)
      goto fail;

   NvHandle hClient = 0;
   if (rm_alloc(dev->ctl_fd, 0, 0, &hClient, NV01_ROOT_CLIENT, NULL, 0) != NV_OK)
      goto fail;
   dev->hClient = hClient;

   NV0000_CTRL_GPU_ATTACH_IDS_PARAMS attach = {0};
   attach.gpuIds[0] = pdev->props.gpu_id;
   attach.gpuIds[1] = NV0000_CTRL_GPU_INVALID_ID;
   if (rm_control(dev->ctl_fd, hClient, hClient, NV0000_CTRL_CMD_GPU_ATTACH_IDS,
                  &attach, sizeof(attach)) != NV_OK)
      goto fail;

   dev->dev_fd = open(pdev->dev_path, O_RDWR | O_CLOEXEC);
   if (dev->dev_fd < 0)
      goto fail;
   nv_ioctl_register_fd_t reg_fd = { .ctl_fd = dev->ctl_fd };
   if (nv_ioctl(dev->dev_fd, NV_ESC_REGISTER_FD, &reg_fd, sizeof(reg_fd)) < 0)
      goto fail;

   dev->hDevice = alloc_handle(dev);
   NV0080_ALLOC_PARAMETERS da = {
      .deviceId = pdev->props.device_instance,
      .hClientShare = hClient,
      .vaMode = NV_DEVICE_ALLOCATION_VAMODE_MULTIPLE_VASPACES,
   };
   if (rm_alloc(dev->ctl_fd, hClient, hClient, &dev->hDevice, NV01_DEVICE_0,
                &da, sizeof(da)) != NV_OK)
      goto fail;

   dev->hSubDev = alloc_handle(dev);
   NV2080_ALLOC_PARAMETERS sa = { .subDeviceId = 0 };
   if (rm_alloc(dev->ctl_fd, hClient, dev->hDevice, &dev->hSubDev, NV20_SUBDEVICE_0,
                &sa, sizeof(sa)) != NV_OK)
      goto fail;

   dev->hVASpace = alloc_handle(dev);
   NV_VASPACE_ALLOCATION_PARAMETERS va = {
      .index = NV_VASPACE_ALLOCATION_INDEX_GPU_NEW,
      .flags = NV_VASPACE_ALLOCATION_FLAGS_RETRY_PTE_ALLOC_IN_SYS |
               NV_VASPACE_ALLOCATION_FLAGS_OPTIMIZE_PTETABLE_MEMPOOL_USAGE |
               NV_VASPACE_ALLOCATION_FLAGS_PTETABLE_HEAP_MANAGED |
               NV_VASPACE_ALLOCATION_FLAGS_ALLOW_ZERO_ADDRESS,
      .vaSize = 1ULL << 40,
      .vaBase = 0,
   };
   if (rm_alloc(dev->ctl_fd, hClient, dev->hDevice, &dev->hVASpace, FERMI_VASPACE_A,
                &va, sizeof(va)) != NV_OK) {
      va.flags = NV_VASPACE_ALLOCATION_FLAGS_RETRY_PTE_ALLOC_IN_SYS |
                 NV_VASPACE_ALLOCATION_FLAGS_ALLOW_ZERO_ADDRESS;
      if (rm_alloc(dev->ctl_fd, hClient, dev->hDevice, &dev->hVASpace, FERMI_VASPACE_A,
                   &va, sizeof(va)) != NV_OK)
         goto fail;
   }

   dev->hUserModeBar1 = alloc_handle(dev);
   NV_HOPPER_USERMODE_A_PARAMS ump_bar1 = { .bBar1Mapping = NV_TRUE };
   void *um_params = (pdev->props.cls_usermode == HOPPER_USERMODE_A) ? (void *)&ump_bar1 : NULL;
   uint32_t um_sz = (pdev->props.cls_usermode == HOPPER_USERMODE_A) ? sizeof(ump_bar1) : 0;
   if (rm_alloc(dev->ctl_fd, hClient, dev->hSubDev, &dev->hUserModeBar1,
                pdev->props.cls_usermode, um_params, um_sz) != NV_OK)
      goto fail;

   dev->usermode_bar1 = rm_map_cpu(dev->ctl_fd, pdev->dev_path, hClient, dev->hSubDev,
                                   dev->hUserModeBar1, 0, NVC361_NV_USERMODE__SIZE,
                                   PROT_READ | PROT_WRITE);
   if (!dev->usermode_bar1)
      goto fail;

   dev->hUserModeMmio = alloc_handle(dev);
   NV_HOPPER_USERMODE_A_PARAMS ump_mmio = { .bBar1Mapping = NV_FALSE };
   void *mmio_params = (pdev->props.cls_usermode == HOPPER_USERMODE_A) ? (void *)&ump_mmio : NULL;
   if (rm_alloc(dev->ctl_fd, hClient, dev->hSubDev, &dev->hUserModeMmio,
                pdev->props.cls_usermode, mmio_params, um_sz) == NV_OK) {
      dev->usermode_mmio = rm_map_cpu(dev->ctl_fd, pdev->dev_path, hClient, dev->hSubDev,
                                      dev->hUserModeMmio, 0, NVC361_NV_USERMODE__SIZE,
                                      PROT_READ);
   }

   *dev_out = dev;
   return 0;

fail:
   nvopen_dev_destroy(dev);
   return -ENOMEM;
}

void
nvopen_dev_destroy(struct nvopen_dev *dev)
{
   if (!dev)
      return;
   if (dev->usermode_mmio) {
      rm_unmap_cpu(dev->ctl_fd, dev->hClient, dev->hSubDev, dev->hUserModeMmio,
                   (void *)dev->usermode_mmio, NVC361_NV_USERMODE__SIZE);
   }
   if (dev->usermode_bar1) {
      rm_unmap_cpu(dev->ctl_fd, dev->hClient, dev->hSubDev, dev->hUserModeBar1,
                   dev->usermode_bar1, NVC361_NV_USERMODE__SIZE);
   }
   if (dev->hClient && dev->ctl_fd >= 0)
      rm_free(dev->ctl_fd, dev->hClient, 0, dev->hClient);
   if (dev->dev_fd >= 0)
      close(dev->dev_fd);
   if (dev->ctl_fd >= 0)
      close(dev->ctl_fd);
   if (dev->drm_fd >= 0)
      close(dev->drm_fd);
   if (dev->va_trackers) {
      for (uint32_t i = 0; i < dev->va_tracker_cap; i++) {
         if (dev->va_trackers[i].va_handle != 0 &&
             dev->va_trackers[i].va_handle != UINT32_MAX) {
            free(dev->va_trackers[i].spans);
         }
      }
      free(dev->va_trackers);
   }
   pthread_mutex_destroy(&dev->chan_list_mtx);
   pthread_mutex_destroy(&dev->va_map_mtx);
   pthread_mutex_destroy(&dev->internal_va_mtx);
   free(dev);
}

int
nvopen_dev_drm_fd(const struct nvopen_dev *dev)
{
   return dev->drm_fd;
}

uint64_t
nvopen_dev_get_timestamp(struct nvopen_dev *dev)
{
   if (dev->usermode_mmio) {
      const volatile uint32_t *hi_p = (const volatile uint32_t *)(dev->usermode_mmio + NVC361_TIME_1);
      const volatile uint32_t *lo_p = (const volatile uint32_t *)(dev->usermode_mmio + NVC361_TIME_0);
      uint32_t hi1 = *hi_p;
      for (int i = 0; i < 8; i++) {
         uint32_t lo = *lo_p;
         uint32_t hi2 = *hi_p;
         if (hi1 == hi2)
            return ((uint64_t)hi2 << 32) | lo;
         hi1 = hi2;
      }
   }
   NV2080_CTRL_TIMER_GET_TIME_PARAMS tmr = {0};
   if (rm_control(dev->ctl_fd, dev->hClient, dev->hSubDev,
                  NV2080_CTRL_CMD_TIMER_GET_TIME, &tmr, sizeof(tmr)) == NV_OK)
      return tmr.time_nsec;
   return 0;
}

int
nvopen_dev_wait_syncs(struct nvopen_dev *dev,
                    const struct nvopen_sync_op *waits,
                    uint32_t wait_count)
{
   for (uint32_t i = 0; i < wait_count; i++) {
      uint32_t h = waits[i].syncobj;
      uint64_t pt = waits[i].timeline_value;
      if (h == 0)
         continue;
      int rc = (pt > 0)
               ? drmSyncobjTimelineWait(dev->drm_fd, &h, &pt, 1, INT64_MAX,
                                        DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE, NULL)
               : drmSyncobjWait(dev->drm_fd, &h, 1, INT64_MAX,
                                DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE, NULL);
      if (rc != 0)
         return -errno;
   }
   return 0;
}

int
nvopen_dev_signal_syncs(struct nvopen_dev *dev,
                      const struct nvopen_sync_op *signals,
                      uint32_t signal_count)
{
   for (uint32_t i = 0; i < signal_count; i++) {
      uint32_t h = signals[i].syncobj;
      uint64_t pt = signals[i].timeline_value;
      if (h == 0)
         continue;
      int rc = (pt > 0)
               ? drmSyncobjTimelineSignal(dev->drm_fd, &h, &pt, 1)
               : drmSyncobjSignal(dev->drm_fd, &h, 1);
      if (rc != 0)
         return -errno;
   }
   return 0;
}

static int
alloc_phys_mem(struct nvopen_dev *dev, uint64_t size_B, uint64_t align_B,
               bool vram, bool coherent, bool allow_compr,
               uint8_t *pte_kind_inout, uint32_t *page_size_out,
               NvHandle *hMem_out)
{
   NvHandle hMem = 0;
   NVOS32_PARAMETERS vh = {0};
   vh.hRoot = dev->hClient;
   vh.hObjectParent = dev->hDevice;
   vh.function = NVOS32_FUNCTION_ALLOC_SIZE;
   vh.data.AllocSize.owner = NVOPEN_OWNER_TAG;
   vh.data.AllocSize.type = NVOS32_TYPE_IMAGE;
   vh.data.AllocSize.size = size_B;

   uint32_t chosen_page_B = 4096u;

   if (vram) {
      const uint8_t gen_kind = (uint8_t)dev->pdev->props.generic_page_kind;
      const uint8_t req_kind = pte_kind_inout ? *pte_kind_inout : 0;
      const bool use_huge = (size_B >= (2ULL << 20)) &&
                            ((size_B & 0x1fffffULL) == 0) &&
                            (align_B <= (2ULL << 20) || (align_B & 0x1fffffULL) == 0);
      const bool use_big = !use_huge &&
                           (size_B >= 65536ULL) &&
                           ((size_B & 0xffffULL) == 0) &&
                           (align_B <= 65536ULL || (align_B & 0xffffULL) == 0);
      const bool explicit_compr = (req_kind != 0 && req_kind != gen_kind);
      const bool pool_compr = (req_kind == 0 && allow_compr &&
                               dev->pdev->props.cls_eng3d >= 0xcd97u);
      const bool want_compr = (use_huge || use_big) && (explicit_compr || pool_compr);
      const uint8_t compr_fmt = explicit_compr ? req_kind : 0x08u;

      uint32_t st = NV_ERR_GENERIC;
      bool got_compr = false;

      if (use_huge) {
         for (int pass = want_compr ? 0 : 1; pass < 2 && st != NV_OK; pass++) {
            bool try_c = (pass == 0);
            vh.data.AllocSize.hMemory = hMem = alloc_handle(dev);
            vh.data.AllocSize.size = size_B;
            vh.data.AllocSize.alignment = align_B > (2ULL << 20) ? align_B : (2ULL << 20);
            vh.data.AllocSize.format = try_c ? compr_fmt : 0;
            vh.data.AllocSize.attr = DRF_DEF(OS32, _ATTR, _LOCATION, _VIDMEM) |
                                     DRF_DEF(OS32, _ATTR, _PAGE_SIZE, _HUGE) |
                                     (try_c ? DRF_DEF(OS32, _ATTR, _COMPR, _ANY)
                                            : DRF_DEF(OS32, _ATTR, _COMPR, _NONE)) |
                                     DRF_DEF(OS32, _ATTR, _COHERENCY, _WRITE_COMBINE);
            vh.data.AllocSize.attr2 = DRF_DEF(OS32, _ATTR2, _PAGE_SIZE_HUGE, _2MB) |
                                      (try_c ? DRF_DEF(OS32, _ATTR2, _ZBC, _PREFER_ZBC)
                                             : DRF_DEF(OS32, _ATTR2, _ZBC, _PREFER_NO_ZBC)) |
                                      DRF_DEF(OS32, _ATTR2, _GPU_CACHEABLE, _YES);
            vh.data.AllocSize.flags = NVOS32_ALLOC_FLAGS_MEMORY_HANDLE_PROVIDED |
                                      NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE |
                                      NVOS32_ALLOC_FLAGS_PERSISTENT_VIDMEM;
            st = rm_vid_heap(dev->ctl_fd, &vh);
            if (st == NV_OK) {
               chosen_page_B = 2u << 20;
               got_compr = try_c && !FLD_TEST_DRF(OS32, _ATTR, _COMPR, _NONE, vh.data.AllocSize.attr);
            }
         }
      }

      if (st != NV_OK && (use_huge || use_big)) {
         for (int pass = want_compr ? 0 : 1; pass < 2 && st != NV_OK; pass++) {
            bool try_c = (pass == 0);
            vh.data.AllocSize.hMemory = hMem = alloc_handle(dev);
            vh.data.AllocSize.size = size_B;
            vh.data.AllocSize.alignment = align_B > 65536ULL ? align_B : 65536ULL;
            vh.data.AllocSize.format = try_c ? compr_fmt : 0;
            vh.data.AllocSize.attr = DRF_DEF(OS32, _ATTR, _LOCATION, _VIDMEM) |
                                     DRF_DEF(OS32, _ATTR, _PAGE_SIZE, _BIG) |
                                     (try_c ? DRF_DEF(OS32, _ATTR, _COMPR, _ANY)
                                            : DRF_DEF(OS32, _ATTR, _COMPR, _NONE)) |
                                     DRF_DEF(OS32, _ATTR, _COHERENCY, _WRITE_COMBINE);
            vh.data.AllocSize.attr2 = (try_c ? DRF_DEF(OS32, _ATTR2, _ZBC, _PREFER_ZBC)
                                             : DRF_DEF(OS32, _ATTR2, _ZBC, _PREFER_NO_ZBC)) |
                                      DRF_DEF(OS32, _ATTR2, _GPU_CACHEABLE, _YES);
            vh.data.AllocSize.flags = NVOS32_ALLOC_FLAGS_MEMORY_HANDLE_PROVIDED |
                                      NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE |
                                      NVOS32_ALLOC_FLAGS_PERSISTENT_VIDMEM;
            st = rm_vid_heap(dev->ctl_fd, &vh);
            if (st == NV_OK) {
               chosen_page_B = 65536u;
               got_compr = try_c && !FLD_TEST_DRF(OS32, _ATTR, _COMPR, _NONE, vh.data.AllocSize.attr);
            }
         }
      }

      if (st != NV_OK) {
         vh.data.AllocSize.hMemory = hMem = alloc_handle(dev);
         vh.data.AllocSize.size = size_B;
         vh.data.AllocSize.alignment = align_B > 4096ULL ? align_B : 4096ULL;
         vh.data.AllocSize.format = 0;
         vh.data.AllocSize.attr = DRF_DEF(OS32, _ATTR, _LOCATION, _VIDMEM) |
                                  DRF_DEF(OS32, _ATTR, _PAGE_SIZE, _4KB) |
                                  DRF_DEF(OS32, _ATTR, _COMPR, _NONE) |
                                  DRF_DEF(OS32, _ATTR, _COHERENCY, _WRITE_COMBINE);
         vh.data.AllocSize.attr2 = DRF_DEF(OS32, _ATTR2, _ZBC, _PREFER_NO_ZBC) |
                                   DRF_DEF(OS32, _ATTR2, _GPU_CACHEABLE, _YES);
         vh.data.AllocSize.flags = NVOS32_ALLOC_FLAGS_MEMORY_HANDLE_PROVIDED |
                                   NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE |
                                   NVOS32_ALLOC_FLAGS_PERSISTENT_VIDMEM;
         st = rm_vid_heap(dev->ctl_fd, &vh);
         if (st == NV_OK) {
            chosen_page_B = 4096u;
            got_compr = false;
         }
      }

      if (st != NV_OK)
         return rm_status_to_errno(st);

      if (explicit_compr && pte_kind_inout) {
         if (!got_compr)
            *pte_kind_inout = gen_kind;
         else if (vh.data.AllocSize.format != 0)
            *pte_kind_inout = (uint8_t)vh.data.AllocSize.format;
      }
   } else {
      vh.data.AllocSize.hMemory = hMem = alloc_handle(dev);
      vh.data.AllocSize.alignment = align_B > 4096ULL ? align_B : 4096ULL;
      vh.data.AllocSize.attr = DRF_DEF(OS32, _ATTR, _LOCATION, _PCI) |
                               DRF_DEF(OS32, _ATTR, _PHYSICALITY, _NONCONTIGUOUS) |
                               DRF_DEF(OS32, _ATTR, _PAGE_SIZE, _4KB) |
                               (coherent ? DRF_DEF(OS32, _ATTR, _COHERENCY, _CACHED)
                                         : DRF_DEF(OS32, _ATTR, _COHERENCY, _WRITE_COMBINE));
      vh.data.AllocSize.attr2 = DRF_DEF(OS32, _ATTR2, _ZBC, _PREFER_NO_ZBC) |
                                DRF_DEF(OS32, _ATTR2, _GPU_CACHEABLE, _NO);
      vh.data.AllocSize.flags = NVOS32_ALLOC_FLAGS_MEMORY_HANDLE_PROVIDED |
                                (align_B > 4096ULL ? NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE : 0);
      uint32_t st = rm_vid_heap(dev->ctl_fd, &vh);
      if (st != NV_OK)
         return rm_status_to_errno(st);
   }

   if (page_size_out)
      *page_size_out = chosen_page_B;
   *hMem_out = hMem;
   return 0;
}

int
nvopen_bo_alloc(struct nvopen_dev *dev,
              uint64_t size_B,
              uint64_t align_B,
              bool vram,
              bool allow_gart_fallback,
              bool coherent,
              bool allow_compr,
              uint8_t pte_kind,
              uint16_t tile_mode,
              struct nvopen_bo **bo_out)
{
   size_B = (size_B + 4095ULL) & ~4095ULL;
   if (size_B == 0)
      return -EINVAL;

   NvHandle hMem = 0;
   uint32_t page_size_B = 4096u;
   bool placed_vram = vram;
   int err = alloc_phys_mem(dev, size_B, align_B, vram, coherent, allow_compr,
                            &pte_kind, &page_size_B, &hMem);
   if (err != 0 && vram && allow_gart_fallback) {
      placed_vram = false;
      page_size_B = 4096u;
      if (pte_kind != 0)
         pte_kind = (uint8_t)dev->pdev->props.generic_page_kind;
      err = alloc_phys_mem(dev, size_B, align_B, false, true, false,
                           NULL, &page_size_B, &hMem);
   }
   if (err != 0)
      return err;

   struct nvopen_bo *bo = calloc(1, sizeof(*bo));
   if (!bo) {
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, hMem);
      return -ENOMEM;
   }

   pthread_mutex_init(&bo->gem_mtx, NULL);
   bo->dev = dev;
   bo->imported_dmabuf_fd = -1;
   bo->owns_rm = true;
   bo->owns_gem = false;
   bo->info = (struct nvopen_bo_info) {
      .size_B = size_B,
      .page_size_B = page_size_B,
      .rm_handle = hMem,
      .pte_kind = pte_kind,
      .tile_mode = tile_mode,
      .is_vidmem = placed_vram,
      .is_coherent = !placed_vram ? coherent : true,
   };

   *bo_out = bo;
   return 0;
}

static int
nvopen_bo_ensure_gem_locked(struct nvopen_bo *bo)
{
   if (bo->info.gem_handle != 0)
      return 0;

   struct nvopen_dev *dev = bo->dev;
   int exp_fd = open("/dev/nvidiactl", O_RDWR | O_CLOEXEC);
   if (exp_fd < 0)
      return -errno;

   NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TO_FD_PARAMS exp = {
      .object = {
         .type = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TYPE_RM,
         .data.rmObject = {
            .hDevice = dev->hDevice,
            .hParent = dev->hDevice,
            .hObject = bo->info.rm_handle,
         },
      },
      .fd = exp_fd,
   };
   uint32_t st = rm_control(dev->ctl_fd, dev->hClient, dev->hClient,
                            NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD,
                            &exp, sizeof(exp));
   if (st != NV_OK) {
      close(exp_fd);
      return rm_status_to_errno(st);
   }

   struct NvKmsKapiPrivImportMemoryParams kms_imp = {
      .memFd = exp_fd,
   };
   if (bo->info.pte_kind != 0 || bo->info.tile_mode != 0) {
      kms_imp.surfaceParams.layout = NvKmsSurfaceMemoryLayoutBlockLinear;
      kms_imp.surfaceParams.blockLinear.log2GobsPerBlock.x = bo->info.tile_mode & 0xfu;
      kms_imp.surfaceParams.blockLinear.log2GobsPerBlock.y = (bo->info.tile_mode >> 4) & 0xfu;
      kms_imp.surfaceParams.blockLinear.log2GobsPerBlock.z = (bo->info.tile_mode >> 8) & 0xfu;
      kms_imp.surfaceParams.blockLinear.genericMemory =
         (bo->info.pte_kind == dev->pdev->props.generic_page_kind) ? NV_TRUE : NV_FALSE;
   } else {
      kms_imp.surfaceParams.layout = NvKmsSurfaceMemoryLayoutPitch;
   }

   struct drm_nvidia_gem_import_nvkms_memory_params gem_imp = {
      .mem_size = bo->info.size_B,
      .nvkms_params_ptr = (uint64_t)(uintptr_t)&kms_imp,
      .nvkms_params_size = sizeof(kms_imp),
   };
   int rc = drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_GEM_IMPORT_NVKMS_MEMORY, &gem_imp);
   int saved_errno = errno;
   close(exp_fd);
   if (rc < 0)
      return -saved_errno;

   bo->info.gem_handle = gem_imp.handle;
   bo->owns_gem = true;
   return 0;
}

static int
nvopen_bo_ensure_mmap_offset(struct nvopen_bo *bo, uint64_t *map_offset_out)
{
   int err = 0;
   pthread_mutex_lock(&bo->gem_mtx);
   if (bo->info.map_offset == 0 && bo->imported_dmabuf_fd < 0) {
      err = nvopen_bo_ensure_gem_locked(bo);
      if (err == 0) {
         struct drm_nvidia_gem_map_offset_params off = {
            .handle = bo->info.gem_handle,
         };
         if (drm_ioctl_retry(bo->dev->drm_fd, DRM_IOCTL_NVIDIA_GEM_MAP_OFFSET, &off) < 0)
            err = -errno;
         else
            bo->info.map_offset = off.offset;
      }
   }
   if (err == 0 && map_offset_out)
      *map_offset_out = bo->info.map_offset;
   pthread_mutex_unlock(&bo->gem_mtx);
   return err;
}

void *
nvopen_bo_map(struct nvopen_bo *bo, int prot, void *fixed_addr)
{
   int flags = MAP_SHARED | (fixed_addr ? MAP_FIXED : 0);
   if (bo->imported_dmabuf_fd >= 0 && bo->info.map_offset == 0) {
      void *p = mmap(fixed_addr, bo->info.size_B, prot, flags, bo->imported_dmabuf_fd, 0);
      return p == MAP_FAILED ? NULL : p;
   }

   uint64_t off = 0;
   if (nvopen_bo_ensure_mmap_offset(bo, &off) != 0)
      return NULL;

   void *p = mmap(fixed_addr, bo->info.size_B, prot, flags, bo->dev->drm_fd, (off_t)off);
   return p == MAP_FAILED ? NULL : p;
}

int
nvopen_bo_export_dma_buf(struct nvopen_bo *bo, int *fd_out)
{
   if (bo->imported_dmabuf_fd >= 0 && bo->info.gem_handle == 0) {
      int d = fcntl(bo->imported_dmabuf_fd, F_DUPFD_CLOEXEC, 0);
      if (d < 0)
         return -errno;
      *fd_out = d;
      return 0;
   }

   pthread_mutex_lock(&bo->gem_mtx);
   int err = nvopen_bo_ensure_gem_locked(bo);
   uint32_t gem = bo->info.gem_handle;
   pthread_mutex_unlock(&bo->gem_mtx);
   if (err != 0)
      return err;

   if (drmPrimeHandleToFD(bo->dev->drm_fd, gem, DRM_CLOEXEC | DRM_RDWR, fd_out) < 0)
      return -errno;
   return 0;
}

int
nvopen_bo_import_dma_buf(struct nvopen_dev *dev,
                       int dmabuf_fd,
                       struct nvopen_bo **bo_out)
{
   off_t len = lseek(dmabuf_fd, 0, SEEK_END);
   if (len <= 0)
      return -EINVAL;
   lseek(dmabuf_fd, 0, SEEK_SET);
   uint64_t size_B = ((uint64_t)len + 4095ULL) & ~4095ULL;

   uint32_t gem_handle = 0;
   NvHandle hMem = 0;
   uint64_t map_offset = 0;
   bool is_vidmem = false;
   bool owns_gem = false;

   if (drmPrimeFDToHandle(dev->drm_fd, dmabuf_fd, &gem_handle) == 0) {
      owns_gem = true;
      struct drm_nvidia_gem_identify_object_params ident = { .handle = gem_handle };
      if (drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_GEM_IDENTIFY_OBJECT, &ident) == 0 &&
          ident.object_type == NV_GEM_OBJECT_NVKMS) {
         int exp_fd = open("/dev/nvidiactl", O_RDWR | O_CLOEXEC);
         if (exp_fd >= 0) {
            struct NvKmsKapiPrivExportMemoryParams kms_exp = { .memFd = exp_fd };
            struct drm_nvidia_gem_export_nvkms_memory_params gem_exp = {
               .handle = gem_handle,
               .nvkms_params_ptr = (uint64_t)(uintptr_t)&kms_exp,
               .nvkms_params_size = sizeof(kms_exp),
            };
            if (drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_GEM_EXPORT_NVKMS_MEMORY, &gem_exp) == 0) {
               NvHandle cand = alloc_handle(dev);
               NV0000_CTRL_OS_UNIX_IMPORT_OBJECT_FROM_FD_PARAMS imp = {
                  .fd = exp_fd,
                  .object = {
                     .type = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TYPE_RM,
                     .data.rmObject = {
                        .hDevice = dev->hDevice,
                        .hParent = dev->hDevice,
                        .hObject = cand,
                     },
                  },
               };
               if (rm_control(dev->ctl_fd, dev->hClient, dev->hClient,
                              NV0000_CTRL_CMD_OS_UNIX_IMPORT_OBJECT_FROM_FD,
                              &imp, sizeof(imp)) == NV_OK) {
                  hMem = cand;
                  is_vidmem = true;
               }
            }
            close(exp_fd);
         }
         struct drm_nvidia_gem_map_offset_params off = { .handle = gem_handle };
         if (drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_GEM_MAP_OFFSET, &off) == 0)
            map_offset = off.offset;
      }
   }

   int dup_fd = -1;
   if (hMem == 0) {
      dup_fd = fcntl(dmabuf_fd, F_DUPFD_CLOEXEC, 0);
      if (dup_fd < 0) {
         if (owns_gem)
            drmCloseBufferHandle(dev->drm_fd, gem_handle);
         return -errno;
      }
      NvHandle cand = alloc_handle(dev);
      NV_OS_DESC_MEMORY_ALLOCATION_PARAMS os_desc = {
         .type = NVOS32_TYPE_IMAGE,
         .flags = NVOS32_ALLOC_FLAGS_MAP_NOT_REQUIRED,
         .attr = DRF_DEF(OS32, _ATTR, _LOCATION, _PCI) |
                 DRF_DEF(OS32, _ATTR, _PHYSICALITY, _NONCONTIGUOUS) |
                 DRF_DEF(OS32, _ATTR, _COHERENCY, _CACHED),
         .attr2 = DRF_DEF(OS32, _ATTR2, _GPU_CACHEABLE, _NO),
         .descriptor = (NvP64)(uintptr_t)dup_fd,
         .limit = size_B - 1,
         .descriptorType = NVOS32_DESCRIPTOR_TYPE_OS_FILE_HANDLE,
      };
      uint32_t st = rm_alloc(dev->ctl_fd, dev->hClient, dev->hDevice, &cand,
                             NV01_MEMORY_SYSTEM_OS_DESCRIPTOR, &os_desc, sizeof(os_desc));
      if (st != NV_OK) {
         close(dup_fd);
         if (owns_gem)
            drmCloseBufferHandle(dev->drm_fd, gem_handle);
         return rm_status_to_errno(st);
      }
      hMem = cand;
   }

   struct nvopen_bo *bo = calloc(1, sizeof(*bo));
   if (!bo) {
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, hMem);
      if (dup_fd >= 0)
         close(dup_fd);
      if (owns_gem)
         drmCloseBufferHandle(dev->drm_fd, gem_handle);
      return -ENOMEM;
   }

   pthread_mutex_init(&bo->gem_mtx, NULL);
   bo->dev = dev;
   bo->imported_dmabuf_fd = dup_fd;
   bo->owns_rm = true;
   bo->owns_gem = owns_gem;
   bo->info = (struct nvopen_bo_info) {
      .size_B = size_B,
      .map_offset = map_offset,
      .page_size_B = is_vidmem ? 65536u : 4096u,
      .gem_handle = gem_handle,
      .rm_handle = hMem,
      .pte_kind = 0,
      .tile_mode = 0,
      .is_vidmem = is_vidmem,
      .is_coherent = true,
   };

   *bo_out = bo;
   return 0;
}

void
nvopen_bo_unref(struct nvopen_bo *bo)
{
   if (!bo)
      return;

   struct nvopen_dev *dev = bo->dev;
   if (bo->owns_gem && bo->info.gem_handle)
      drmCloseBufferHandle(dev->drm_fd, bo->info.gem_handle);
   if (bo->owns_rm && bo->info.rm_handle)
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, bo->info.rm_handle);
   if (bo->imported_dmabuf_fd >= 0)
      close(bo->imported_dmabuf_fd);
   pthread_mutex_destroy(&bo->gem_mtx);
   free(bo);
}

const struct nvopen_bo_info *
nvopen_bo_get_info(const struct nvopen_bo *bo)
{
   return &bo->info;
}

uint32_t
nvopen_bo_log_handle(const struct nvopen_bo *bo)
{
   return bo->info.rm_handle;
}

int
nvopen_va_alloc(struct nvopen_dev *dev,
              uint64_t fixed_addr,
              uint64_t size_B,
              uint64_t align_B,
              bool fixed,
              bool sparse,
              uint32_t *va_handle_out,
              uint64_t *addr_out)
{
   NvHandle hVA = alloc_handle(dev);
   uint32_t flags = NVOS32_ALLOC_FLAGS_VIRTUAL |
                    NVOS32_ALLOC_FLAGS_PREFER_PTES_IN_SYSMEMORY |
                    (sparse ? NVOS32_ALLOC_FLAGS_SPARSE : NVOS32_ALLOC_FLAGS_LAZY);

   if (fixed) {
      flags |= NVOS32_ALLOC_FLAGS_FIXED_ADDRESS_ALLOCATE |
               NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE;
   } else if (align_B > 0) {
      flags |= NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE;
   }

   uint32_t attr = 0;
   if ((fixed_addr | size_B) & 0xffffULL) {
      attr = DRF_DEF(OS32, _ATTR, _PAGE_SIZE, _4KB);
   } else if ((fixed_addr | size_B) & 0x1fffffULL) {
      attr = DRF_DEF(OS32, _ATTR, _PAGE_SIZE, _BIG);
   }

   NV_MEMORY_ALLOCATION_PARAMS va_params = {
      .owner = NVOPEN_OWNER_TAG,
      .type = NVOS32_TYPE_DMA,
      .flags = flags,
      .attr = attr,
      .offset = fixed ? fixed_addr : 0,
      .size = size_B,
      .alignment = fixed ? 4096ULL : (align_B ? align_B : 4096ULL),
      .hVASpace = dev->hVASpace,
   };
   uint32_t st = rm_alloc(dev->ctl_fd, dev->hClient, dev->hDevice, &hVA,
                          NV50_MEMORY_VIRTUAL, &va_params, sizeof(va_params));
   if (st != NV_OK)
      return rm_status_to_errno(st);

   *va_handle_out = hVA;
   *addr_out = va_params.offset;
   return 0;
}

static struct nvopen_va_tracker *
va_tracker_get_locked(struct nvopen_dev *dev, uint32_t va_handle, bool create)
{
   if (va_handle == 0 || va_handle == UINT32_MAX)
      return NULL;

   if (dev->va_tracker_cap > 0) {
      uint32_t mask = dev->va_tracker_cap - 1u;
      uint32_t idx = (va_handle * 2654435761u) & mask;
      for (uint32_t step = 0; step < dev->va_tracker_cap; step++) {
         struct nvopen_va_tracker *tr = &dev->va_trackers[idx];
         if (tr->va_handle == va_handle)
            return tr;
         if (tr->va_handle == 0)
            break;
         idx = (idx + 1u) & mask;
      }
   }

   if (!create)
      return NULL;

   if ((dev->va_tracker_used + 1u) * 2u >= dev->va_tracker_cap) {
      uint32_t new_cap = dev->va_tracker_cap ? dev->va_tracker_cap * 2u : 1024u;
      struct nvopen_va_tracker *nt = calloc(new_cap, sizeof(*nt));
      if (!nt)
         return NULL;
      uint32_t new_mask = new_cap - 1u;
      uint32_t live = 0;
      for (uint32_t i = 0; i < dev->va_tracker_cap; i++) {
         struct nvopen_va_tracker *old = &dev->va_trackers[i];
         if (old->va_handle != 0 && old->va_handle != UINT32_MAX) {
            uint32_t idx = (old->va_handle * 2654435761u) & new_mask;
            while (nt[idx].va_handle != 0)
               idx = (idx + 1u) & new_mask;
            nt[idx] = *old;
            live++;
         }
      }
      free(dev->va_trackers);
      dev->va_trackers = nt;
      dev->va_tracker_cap = new_cap;
      dev->va_tracker_used = live;
   }

   uint32_t mask = dev->va_tracker_cap - 1u;
   uint32_t idx = (va_handle * 2654435761u) & mask;
   struct nvopen_va_tracker *tomb = NULL;
   for (;;) {
      struct nvopen_va_tracker *tr = &dev->va_trackers[idx];
      if (tr->va_handle == 0) {
         if (tomb)
            tr = tomb;
         else
            dev->va_tracker_used++;
         tr->va_handle = va_handle;
         tr->count = 0;
         tr->cap = 0;
         tr->spans = NULL;
         return tr;
      }
      if (tr->va_handle == UINT32_MAX && !tomb)
         tomb = tr;
      idx = (idx + 1u) & mask;
   }
}

static int
va_tracker_unbind_locked(struct nvopen_dev *dev,
                         struct nvopen_va_tracker *tr,
                         uint64_t req_lo,
                         uint64_t req_hi)
{
   if (!tr || tr->count == 0 || req_lo >= req_hi)
      return 0;

   uint32_t lo = 0, hi = tr->count;
   while (lo < hi) {
      uint32_t mid = lo + (hi - lo) / 2u;
      if (tr->spans[mid].hi <= req_lo)
         lo = mid + 1u;
      else
         hi = mid;
   }

   uint32_t idx = lo;
   while (idx < tr->count && tr->spans[idx].lo < req_hi) {
      struct nvopen_va_span s = tr->spans[idx];
      uint64_t ov_lo = req_lo > s.lo ? req_lo : s.lo;
      uint64_t ov_hi = req_hi < s.hi ? req_hi : s.hi;
      uint32_t st = rm_unmap_gpu(dev->ctl_fd, dev->hClient, dev->hDevice,
                                 tr->va_handle, 0, ov_lo, ov_hi - ov_lo);
      if (st != NV_OK)
         return rm_status_to_errno(st);

      if (ov_lo == s.lo && ov_hi == s.hi) {
         if (idx + 1u < tr->count) {
            memmove(&tr->spans[idx], &tr->spans[idx + 1u],
                    (tr->count - idx - 1u) * sizeof(*tr->spans));
         }
         tr->count--;
      } else if (ov_lo == s.lo) {
         tr->spans[idx].lo = ov_hi;
         break;
      } else if (ov_hi == s.hi) {
         tr->spans[idx].hi = ov_lo;
         idx++;
      } else {
         if (tr->count == tr->cap) {
            uint32_t new_cap = tr->cap ? tr->cap * 2u : 16u;
            struct nvopen_va_span *ns = realloc(tr->spans, new_cap * sizeof(*ns));
            if (!ns)
               return -ENOMEM;
            tr->spans = ns;
            tr->cap = new_cap;
         }
         if (idx + 1u < tr->count) {
            memmove(&tr->spans[idx + 2u], &tr->spans[idx + 1u],
                    (tr->count - idx - 1u) * sizeof(*tr->spans));
         }
         tr->spans[idx].hi = ov_lo;
         tr->spans[idx + 1u] = (struct nvopen_va_span){ .lo = ov_hi, .hi = s.hi };
         tr->count++;
         break;
      }
   }
   return 0;
}

static int
va_tracker_insert_locked(struct nvopen_va_tracker *tr, uint64_t lo, uint64_t hi)
{
   uint32_t a = 0, b = tr->count;
   while (a < b) {
      uint32_t mid = a + (b - a) / 2u;
      if (tr->spans[mid].lo < lo)
         a = mid + 1u;
      else
         b = mid;
   }

   if (tr->count == tr->cap) {
      uint32_t new_cap = tr->cap ? tr->cap * 2u : 8u;
      struct nvopen_va_span *ns = realloc(tr->spans, new_cap * sizeof(*ns));
      if (!ns)
         return -ENOMEM;
      tr->spans = ns;
      tr->cap = new_cap;
   }

   if (a < tr->count) {
      memmove(&tr->spans[a + 1u], &tr->spans[a],
              (tr->count - a) * sizeof(*tr->spans));
   }
   tr->spans[a] = (struct nvopen_va_span){ .lo = lo, .hi = hi };
   tr->count++;
   return 0;
}

void
nvopen_va_free(struct nvopen_dev *dev, uint32_t va_handle)
{
   if (!va_handle)
      return;

   pthread_mutex_lock(&dev->va_map_mtx);
   struct nvopen_va_tracker *tr = va_tracker_get_locked(dev, va_handle, false);
   if (tr) {
      free(tr->spans);
      tr->spans = NULL;
      tr->count = 0;
      tr->cap = 0;
      tr->va_handle = UINT32_MAX;
   }
   pthread_mutex_unlock(&dev->va_map_mtx);

   rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, va_handle);
}

int
nvopen_va_unbind(struct nvopen_dev *dev,
               uint32_t va_handle,
               uint64_t va_addr,
               uint64_t range_B)
{
   if (range_B == 0)
      return 0;

   pthread_mutex_lock(&dev->va_map_mtx);
   struct nvopen_va_tracker *tr = va_tracker_get_locked(dev, va_handle, false);
   int err = tr ? va_tracker_unbind_locked(dev, tr, va_addr, va_addr + range_B) : 0;
   pthread_mutex_unlock(&dev->va_map_mtx);
   return err;
}

static int
va_bind_segment_locked(struct nvopen_dev *dev,
                       struct nvopen_va_tracker *tr,
                       uint32_t va_handle,
                       uint64_t va_addr,
                       struct nvopen_bo *bo,
                       uint64_t bo_offset_B,
                       uint64_t range_B,
                       uint32_t base_flags,
                       uint32_t page_flag,
                       uint8_t pte_kind)
{
   if (range_B == 0)
      return 0;

   uint64_t mapped_va = va_addr;
   uint32_t st = rm_map_gpu(dev->ctl_fd, dev->hClient, dev->hDevice, va_handle,
                            bo->info.rm_handle, bo_offset_B, range_B,
                            base_flags | page_flag, pte_kind, &mapped_va);
   if (st != NV_OK)
      return rm_status_to_errno(st);

   return va_tracker_insert_locked(tr, va_addr, va_addr + range_B);
}

int
nvopen_va_bind(struct nvopen_dev *dev,
             uint32_t va_handle,
             uint64_t va_addr,
             struct nvopen_bo *bo,
             uint64_t bo_offset_B,
             uint64_t range_B,
             uint8_t pte_kind)
{
   if (range_B == 0)
      return 0;

   uint32_t base_flags = DRF_DEF(OS46, _FLAGS, _ACCESS, _READ_WRITE) |
                         DRF_DEF(OS46, _FLAGS, _DMA_OFFSET_FIXED, _TRUE) |
                         DRF_DEF(OS46, _FLAGS, _PAGE_KIND_OVERRIDE, _YES);

   if (!bo->info.is_vidmem && bo->info.is_coherent)
      base_flags |= DRF_DEF(OS46, _FLAGS, _CACHE_SNOOP, _ENABLE);

   pthread_mutex_lock(&dev->va_map_mtx);
   struct nvopen_va_tracker *tr = va_tracker_get_locked(dev, va_handle, true);
   if (!tr) {
      pthread_mutex_unlock(&dev->va_map_mtx);
      return -ENOMEM;
   }

   int uerr = va_tracker_unbind_locked(dev, tr, va_addr, va_addr + range_B);
   if (uerr) {
      pthread_mutex_unlock(&dev->va_map_mtx);
      return uerr;
   }

   int err = 0;
   const bool aligned_64k = ((va_addr | bo_offset_B | range_B) & 0xffffULL) == 0;
   if (!bo->info.is_vidmem || bo->info.page_size_B < 65536u || !aligned_64k) {
      uint32_t pf = aligned_64k ? 0 : DRF_DEF(OS46, _FLAGS, _PAGE_SIZE, _4KB);
      err = va_bind_segment_locked(dev, tr, va_handle, va_addr, bo,
                                   bo_offset_B, range_B, base_flags, pf, pte_kind);
   } else if (bo->info.page_size_B >= (2u << 20) &&
              (va_addr & 0x1fffffULL) == (bo_offset_B & 0x1fffffULL)) {
      const uint64_t end_va = va_addr + range_B;
      const uint64_t huge_lo = (va_addr + 0x1fffffULL) & ~0x1fffffULL;
      const uint64_t huge_hi = end_va & ~0x1fffffULL;
      if (huge_lo < huge_hi) {
         if (va_addr < huge_lo) {
            err = va_bind_segment_locked(dev, tr, va_handle, va_addr, bo,
                                         bo_offset_B, huge_lo - va_addr, base_flags,
                                         DRF_DEF(OS46, _FLAGS, _PAGE_SIZE, _BIG), pte_kind);
         }
         if (err == 0) {
            err = va_bind_segment_locked(dev, tr, va_handle, huge_lo, bo,
                                         bo_offset_B + (huge_lo - va_addr),
                                         huge_hi - huge_lo, base_flags,
                                         DRF_DEF(OS46, _FLAGS, _PAGE_SIZE, _HUGE), pte_kind);
         }
         if (err == 0 && huge_hi < end_va) {
            err = va_bind_segment_locked(dev, tr, va_handle, huge_hi, bo,
                                         bo_offset_B + (huge_hi - va_addr),
                                         end_va - huge_hi, base_flags,
                                         DRF_DEF(OS46, _FLAGS, _PAGE_SIZE, _BIG), pte_kind);
         }
      } else {
         err = va_bind_segment_locked(dev, tr, va_handle, va_addr, bo,
                                      bo_offset_B, range_B, base_flags,
                                      DRF_DEF(OS46, _FLAGS, _PAGE_SIZE, _BIG), pte_kind);
      }
   } else {
      err = va_bind_segment_locked(dev, tr, va_handle, va_addr, bo,
                                   bo_offset_B, range_B, base_flags,
                                   DRF_DEF(OS46, _FLAGS, _PAGE_SIZE, _BIG), pte_kind);
   }

   pthread_mutex_unlock(&dev->va_map_mtx);
   return err;
}

static inline uint32_t
pkhdr_inc(int subc, int mthd, unsigned count)
{
   return (1u << 29) | ((uint32_t)count << 16) | ((uint32_t)subc << 13) | ((uint32_t)mthd >> 2);
}

static inline uint32_t
pkhdr_immd(int subc, int mthd, unsigned data)
{
   return (4u << 29) | ((uint32_t)(data & 0x1fff) << 16) | ((uint32_t)subc << 13) | ((uint32_t)mthd >> 2);
}

static uint64_t
alloc_internal_va(struct nvopen_dev *dev, uint64_t size_B)
{
   size_B = (size_B + 0x1fffffULL) & ~0x1fffffULL;
   pthread_mutex_lock(&dev->internal_va_mtx);
   uint64_t addr = 0;
   if (dev->internal_va_next + size_B <= dev->internal_va_end) {
      addr = dev->internal_va_next;
      dev->internal_va_next += size_B;
   }
   pthread_mutex_unlock(&dev->internal_va_mtx);
   return addr;
}

static inline volatile uint64_t *
chan_slot0_ptr(struct nvopen_chan *chan)
{
   return (volatile uint64_t *)(chan->sem_cpu + 0);
}

static inline uint64_t
chan_slot0_va(const struct nvopen_chan *chan)
{
   return chan->sem_va + 0;
}

static inline uint64_t
chan_slot1_va(const struct nvopen_chan *chan)
{
   return chan->sem_va + chan->semsurf_stride;
}

static bool
chan_has_error(const struct nvopen_chan *chan)
{
   const volatile NvNotification *notif = (const volatile NvNotification *)chan->err_cpu;
   return notif && notif->status == 0xffff;
}

void
nvopen_dev_snapshot_chan_marks(struct nvopen_dev *dev,
                             struct nvopen_chan_marks *marks_out)
{
   pthread_mutex_lock(&dev->chan_list_mtx);
   uint32_t n = dev->active_chan_count;
   if (n > NVOPEN_MAX_CHAN_MARKS)
      n = NVOPEN_MAX_CHAN_MARKS;
   marks_out->count = n;
   for (uint32_t i = 0; i < n; i++) {
      const struct nvopen_chan *c = dev->active_chans[i];
      marks_out->chan_handle[i] = c->hChan;
      marks_out->target_seq[i] = __atomic_load_n(&c->sig_seq, __ATOMIC_ACQUIRE);
   }
   pthread_mutex_unlock(&dev->chan_list_mtx);
}

bool
nvopen_dev_chan_marks_passed(struct nvopen_dev *dev,
                           const struct nvopen_chan_marks *marks)
{
   if (marks->count == 0)
      return true;

   bool passed = true;
   pthread_mutex_lock(&dev->chan_list_mtx);
   for (uint32_t m = 0; m < marks->count; m++) {
      uint32_t h = marks->chan_handle[m];
      uint64_t tgt = marks->target_seq[m];
      for (uint32_t i = 0; i < dev->active_chan_count; i++) {
         struct nvopen_chan *c = dev->active_chans[i];
         if (c->hChan == h) {
            uint64_t done = __atomic_load_n(chan_slot0_ptr(c), __ATOMIC_ACQUIRE);
            if (done < tgt && !chan_has_error(c))
               passed = false;
            break;
         }
      }
      if (!passed)
         break;
   }
   pthread_mutex_unlock(&dev->chan_list_mtx);
   return passed;
}

static void
chan_reclaim_inflight_locked(struct nvopen_chan *chan)
{
   uint64_t done = *chan_slot0_ptr(chan);
   while (chan->inflight_head != chan->inflight_tail) {
      const struct nvopen_inflight *it = &chan->inflight[chan->inflight_head];
      if (it->sig_seq > done)
         break;
      chan->inflight_head = (chan->inflight_head + 1u) % NVOPEN_TRACK_SLOTS;
   }
}

static int
chan_ensure_space_locked(struct nvopen_chan *chan, uint32_t needed_gp, uint32_t needed_pb_dw)
{
   for (;;) {
      chan_reclaim_inflight_locked(chan);
      if (chan_has_error(chan))
         return -ENODEV;

      uint32_t count = (chan->inflight_tail + NVOPEN_TRACK_SLOTS - chan->inflight_head) % NVOPEN_TRACK_SLOTS;
      if (count == 0)
         return 0;

      const struct nvopen_inflight *oldest = &chan->inflight[chan->inflight_head];
      uint32_t gp_used = (chan->gp_put + NVOPEN_GPFIFO_ENTRIES - oldest->gp_start) & NVOPEN_GPFIFO_MASK;
      bool pb_ok;
      if (chan->pb_dw_put + needed_pb_dw <= NVOPEN_CTRL_PB_DWORDS) {
         uint32_t pb_used = (chan->pb_dw_put + NVOPEN_CTRL_PB_DWORDS - oldest->pb_dw_start) &
                            (NVOPEN_CTRL_PB_DWORDS - 1u);
         pb_ok = (pb_used + needed_pb_dw + 64u < NVOPEN_CTRL_PB_DWORDS);
      } else {
         pb_ok = (oldest->pb_dw_start < chan->pb_dw_put) &&
                 (oldest->pb_dw_start > needed_pb_dw + 64u);
      }

      if (count + 2u < NVOPEN_TRACK_SLOTS &&
          gp_used + needed_gp + 8u < NVOPEN_GPFIFO_ENTRIES &&
          pb_ok)
         return 0;

      struct timespec ts = { .tv_sec = 0, .tv_nsec = 50000 };
      nanosleep(&ts, NULL);
   }
}

static void
chan_write_gp_entry_locked(struct nvopen_chan *chan, uint64_t addr, uint32_t size_B,
                           bool subroutine, bool no_prefetch)
{
   uint32_t hi_ext = (uint32_t)(addr >> 40);
   if (hi_ext != chan->ext_base_hi &&
       chan->dev->pdev->props.cls_gpfifo >= HOPPER_CHANNEL_GPFIFO_A) {
      uint32_t idx = chan->gp_put * 2u;
      chan->gpfifo[idx + 0] = DRF_NUM(C86F, _GP_ENTRY0, _PB_EXTENDED_BASE_OPERAND, hi_ext);
      chan->gpfifo[idx + 1] = DRF_DEF(C86F, _GP_ENTRY1, _OPCODE, _SET_PB_SEGMENT_EXTENDED_BASE);
      chan->gp_put = (chan->gp_put + 1u) & NVOPEN_GPFIFO_MASK;
      chan->ext_base_hi = hi_ext;
   }

   uint32_t idx = chan->gp_put * 2u;
   chan->gpfifo[idx + 0] = (uint32_t)(addr & ~3ULL);
   chan->gpfifo[idx + 1] = ((uint32_t)((addr >> 32) & 0xffULL)) |
                           (subroutine ? (1u << 9) : 0u) |
                           ((size_B >> 2) << 10) |
                           (no_prefetch ? (1u << 31) : 0u);
   chan->gp_put = (chan->gp_put + 1u) & NVOPEN_GPFIFO_MASK;
}

static void
chan_kickoff_locked(struct nvopen_chan *chan)
{
#if defined(__x86_64__) || defined(__i386__)
   __asm__ volatile("sfence" ::: "memory");
#else
   __sync_synchronize();
#endif
   chan->userd_cpu[0x8c / 4] = chan->gp_put;
#if defined(__x86_64__) || defined(__i386__)
   __asm__ volatile("sfence" ::: "memory");
#else
   __sync_synchronize();
#endif
   volatile uint32_t *doorbell =
      (volatile uint32_t *)((uint8_t *)chan->dev->usermode_bar1 + NVC361_NOTIFY_CHANNEL_PENDING);
   *doorbell = chan->work_submit_token;
}

static uint32_t *
chan_alloc_ctrl_pb_locked(struct nvopen_chan *chan, uint32_t dw_count, uint64_t *va_out)
{
   if (chan->pb_dw_put + dw_count > NVOPEN_CTRL_PB_DWORDS)
      chan->pb_dw_put = 0;
   uint32_t off_dw = chan->pb_dw_put;
   chan->pb_dw_put = (chan->pb_dw_put + dw_count) & (NVOPEN_CTRL_PB_DWORDS - 1u);
   *va_out = chan->ctrl_pb_va + (uint64_t)off_dw * 4ULL;
   return &chan->ctrl_pb[off_dw];
}

int
nvopen_chan_create(struct nvopen_dev *dev,
                 uint32_t engine_mask,
                 struct nvopen_chan **chan_out)
{
   bool pure_copy = (engine_mask == NVOPEN_CHAN_ENGINE_COPY) && dev->pdev->ce_engine != 0;
   uint32_t chan_engine_type = pure_copy ? dev->pdev->ce_engine : dev->pdev->gr_engine;

   struct nvopen_chan *chan = calloc(1, sizeof(*chan));
   if (!chan)
      return -ENOMEM;
   chan->dev = dev;
   chan->semsurf_stride = 32u;
   pthread_mutex_init(&chan->mtx, NULL);

   /*
    * Guard [4 KiB, 4 GiB) and [4.5 GiB, 224 GiB) while RM creates the TSG and
    * GR/CILP context buffers so Client RM places internal context mappings in
    * the reserved [224 GiB, 226 GiB) window rather than inside dev->heap.
    */
   uint32_t guard_lo = 0, guard_hi = 0;
   uint64_t guard_addr = 0;
   (void)nvopen_va_alloc(dev, 4096ULL, 0x100000000ULL - 4096ULL, 4096ULL,
                       true /* fixed */, false /* sparse */, &guard_lo, &guard_addr);
   (void)nvopen_va_alloc(dev, 0x120000000ULL, (224ULL << 30) - 0x120000000ULL, 65536ULL,
                       true /* fixed */, false /* sparse */, &guard_hi, &guard_addr);

   uint64_t err_va = alloc_internal_va(dev, 4096);
   if (!err_va ||
       nvopen_va_alloc(dev, err_va, 65536, 65536, true, false, &chan->hErrVA, &err_va) != 0 ||
       alloc_phys_mem(dev, 4096, 4096, false, true, false, NULL, NULL, &chan->hErrMem) != 0)
      goto fail;

   chan->err_cpu = rm_map_cpu(dev->ctl_fd, "/dev/nvidiactl", dev->hClient, dev->hDevice,
                              chan->hErrMem, 0, 4096, PROT_READ | PROT_WRITE);
   if (!chan->err_cpu)
      goto fail;
   memset(chan->err_cpu, 0, 4096);

   uint64_t mapped_err = err_va;
   if (rm_map_gpu(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hErrVA, chan->hErrMem,
                  0, 4096,
                  DRF_DEF(OS46, _FLAGS, _ACCESS, _READ_WRITE) |
                  DRF_DEF(OS46, _FLAGS, _CACHE_SNOOP, _ENABLE) |
                  DRF_DEF(OS46, _FLAGS, _DMA_OFFSET_FIXED, _TRUE),
                  0, &mapped_err) != NV_OK)
      goto fail;

   chan->hErrCtx = alloc_handle(dev);
   NV_CONTEXT_DMA_ALLOCATION_PARAMS cd = {
      .flags = DRF_DEF(OS03, _FLAGS, _MAPPING, _KERNEL) | DRF_DEF(OS03, _FLAGS, _HASH_TABLE, _DISABLE),
      .hMemory = chan->hErrMem,
      .offset = 0,
      .limit = 4095,
   };
   if (rm_alloc(dev->ctl_fd, dev->hClient, dev->hDevice, &chan->hErrCtx,
                NV01_CONTEXT_DMA, &cd, sizeof(cd)) != NV_OK) {
      chan->hErrCtx = 0;
      goto fail;
   }

   chan->hTSG = alloc_handle(dev);
   NV_CHANNEL_GROUP_ALLOCATION_PARAMETERS tp = {
      .hObjectError = chan->hErrCtx,
      .hVASpace = dev->hVASpace,
      .engineType = chan_engine_type,
   };
   if (rm_alloc(dev->ctl_fd, dev->hClient, dev->hDevice, &chan->hTSG,
                KEPLER_CHANNEL_GROUP_A, &tp, sizeof(tp)) != NV_OK) {
      chan->hTSG = 0;
      goto fail;
   }

   uint64_t ring_va_base = alloc_internal_va(dev, 2ULL << 20);
   if (!ring_va_base ||
       nvopen_va_alloc(dev, ring_va_base, 2ULL << 20, 65536, true, false,
                     &chan->hRingVA, &ring_va_base) != 0 ||
       alloc_phys_mem(dev, NVOPEN_RING_ALLOC_B, 4096, false, true, false, NULL, NULL, &chan->hRingMem) != 0)
      goto fail;

   chan->ring_cpu = rm_map_cpu(dev->ctl_fd, "/dev/nvidiactl", dev->hClient, dev->hDevice,
                               chan->hRingMem, 0, NVOPEN_RING_ALLOC_B, PROT_READ | PROT_WRITE);
   if (!chan->ring_cpu)
      goto fail;
   memset(chan->ring_cpu, 0, NVOPEN_RING_ALLOC_B);

   chan->ring_va = ring_va_base;
   if (rm_map_gpu(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hRingVA, chan->hRingMem,
                  0, NVOPEN_RING_ALLOC_B,
                  DRF_DEF(OS46, _FLAGS, _ACCESS, _READ_WRITE) |
                  DRF_DEF(OS46, _FLAGS, _CACHE_SNOOP, _ENABLE) |
                  DRF_DEF(OS46, _FLAGS, _DMA_OFFSET_FIXED, _TRUE),
                  0, &chan->ring_va) != NV_OK)
      goto fail;

   chan->gpfifo = (uint32_t *)(chan->ring_cpu + 8192);
   chan->ctrl_pb = (uint32_t *)(chan->ring_cpu + 131072);
   chan->ctrl_pb_va = chan->ring_va + 131072ULL;

   if (alloc_phys_mem(dev, 4096, 4096, false, true, false, NULL, NULL, &chan->hSemMem) != 0)
      goto fail;
   chan->sem_cpu = rm_map_cpu(dev->ctl_fd, "/dev/nvidiactl", dev->hClient, dev->hDevice,
                              chan->hSemMem, 0, 4096, PROT_READ | PROT_WRITE);
   if (!chan->sem_cpu)
      goto fail;
   memset(chan->sem_cpu, 0, 4096);

   chan->sem_va = ring_va_base + (1ULL << 20);
   if (rm_map_gpu(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hRingVA, chan->hSemMem,
                  0, 4096,
                  DRF_DEF(OS46, _FLAGS, _ACCESS, _READ_WRITE) |
                  DRF_DEF(OS46, _FLAGS, _CACHE_SNOOP, _ENABLE) |
                  DRF_DEF(OS46, _FLAGS, _DMA_OFFSET_FIXED, _TRUE),
                  0, &chan->sem_va) != NV_OK)
      goto fail;

   chan->hSemSurf = alloc_handle(dev);
   NV_SEMAPHORE_SURFACE_ALLOC_PARAMETERS ss_alloc = {
      .hSemaphoreMem = chan->hSemMem,
      .hMaxSubmittedMem = 0,
   };
   if (rm_alloc(dev->ctl_fd, dev->hClient, dev->hSubDev, &chan->hSemSurf,
                NV_SEMAPHORE_SURFACE, &ss_alloc, sizeof(ss_alloc)) != NV_OK) {
      chan->hSemSurf = 0;
      goto fail;
   }

   struct NvKmsKapiPrivImportSemaphoreSurfaceParams kms_ss = {
      .hClient = dev->hClient,
      .hSemaphoreSurface = chan->hSemSurf,
      .semaphoreSurfaceSize = 4096,
   };
   struct drm_nvidia_semsurf_fence_ctx_create_params fctx0 = {
      .index = 0,
      .nvkms_params_ptr = (uint64_t)(uintptr_t)&kms_ss,
      .nvkms_params_size = sizeof(kms_ss),
   };
   if (drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_SEMSURF_FENCE_CTX_CREATE, &fctx0) < 0)
      goto fail;
   chan->sig_fctx_handle = fctx0.handle;

   struct drm_nvidia_semsurf_fence_ctx_create_params fctx1 = {
      .index = 1,
      .nvkms_params_ptr = (uint64_t)(uintptr_t)&kms_ss,
      .nvkms_params_size = sizeof(kms_ss),
   };
   if (drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_SEMSURF_FENCE_CTX_CREATE, &fctx1) < 0)
      goto fail;
   chan->wait_fctx_handle = fctx1.handle;

   if (*(volatile uint64_t *)(chan->sem_cpu + 32 + 16) == UINT64_MAX)
      chan->semsurf_stride = 32u;
   else if (*(volatile uint64_t *)(chan->sem_cpu + 16 + 8) == UINT64_MAX)
      chan->semsurf_stride = 16u;
   else if (*(volatile uint64_t *)(chan->sem_cpu + 64 + 16) == UINT64_MAX)
      chan->semsurf_stride = 64u;

   if (drmSyncobjCreate(dev->drm_fd, 0, &chan->sync_syncobj) != 0)
      goto fail;

   chan->hUserd = alloc_handle(dev);
   {
      NVOS32_PARAMETERS vh = {0};
      vh.hRoot = dev->hClient;
      vh.hObjectParent = dev->hDevice;
      vh.function = NVOS32_FUNCTION_ALLOC_SIZE;
      vh.data.AllocSize.owner = NVOPEN_OWNER_TAG;
      vh.data.AllocSize.hMemory = chan->hUserd;
      vh.data.AllocSize.type = NVOS32_TYPE_DMA;
      vh.data.AllocSize.size = 4096;
      vh.data.AllocSize.alignment = 4096;
      vh.data.AllocSize.attr = DRF_DEF(OS32, _ATTR, _LOCATION, _VIDMEM) |
                               DRF_DEF(OS32, _ATTR, _PAGE_SIZE, _4KB) |
                               DRF_DEF(OS32, _ATTR, _COHERENCY, _UNCACHED);
      vh.data.AllocSize.flags = NVOS32_ALLOC_FLAGS_MEMORY_HANDLE_PROVIDED |
                                NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE |
                                NVOS32_ALLOC_FLAGS_PERSISTENT_VIDMEM;
      if (rm_vid_heap(dev->ctl_fd, &vh) != NV_OK) {
         chan->hUserd = 0;
         goto fail;
      }
   }

   if (!pure_copy) {
      chan->hShare = alloc_handle(dev);
      NV_CTXSHARE_ALLOCATION_PARAMETERS cs = {
         .hVASpace = dev->hVASpace,
         .flags = DRF_DEF(_CTXSHARE, _ALLOCATION_FLAGS, _SUBCONTEXT, _SYNC),
      };
      if (rm_alloc(dev->ctl_fd, dev->hClient, chan->hTSG, &chan->hShare,
                   FERMI_CONTEXT_SHARE_A, &cs, sizeof(cs)) != NV_OK) {
         chan->hShare = 0;
         goto fail;
      }
   }

   chan->hChan = alloc_handle(dev);
   NV_CHANNEL_ALLOC_PARAMS ch_params = {
      .hObjectError = chan->hErrCtx,
      .gpFifoOffset = chan->ring_va + 8192ULL,
      .gpFifoEntries = NVOPEN_GPFIFO_ENTRIES,
      .flags = DRF_NUM(OS04, _FLAGS, _GROUP_CHANNEL_RUNQUEUE, 0),
      .hVASpace = 0,
      .hContextShare = chan->hShare,
      .hUserdMemory = { chan->hUserd },
      .engineType = chan_engine_type,
   };
   if (rm_alloc(dev->ctl_fd, dev->hClient, chan->hTSG, &chan->hChan,
                dev->pdev->props.cls_gpfifo, &ch_params, sizeof(ch_params)) != NV_OK) {
      chan->hChan = 0;
      goto fail;
   }

   chan->userd_cpu = rm_map_cpu(dev->ctl_fd, dev->pdev->dev_path, dev->hClient,
                                dev->hSubDev, chan->hUserd, 0, 4096, PROT_READ | PROT_WRITE);
   if (!chan->userd_cpu)
      goto fail;

   uint16_t bound_subc[5] = {0};
   if (engine_mask & NVOPEN_CHAN_ENGINE_3D) {
      NvHandle h = alloc_handle(dev);
      if (rm_alloc(dev->ctl_fd, dev->hClient, chan->hChan, &h,
                   dev->pdev->props.cls_eng3d, NULL, 0) != NV_OK)
         goto fail;
      bound_subc[0] = dev->pdev->props.cls_eng3d;
   }
   if (engine_mask & NVOPEN_CHAN_ENGINE_COMPUTE) {
      NvHandle h = alloc_handle(dev);
      if (rm_alloc(dev->ctl_fd, dev->hClient, chan->hChan, &h,
                   dev->pdev->props.cls_compute, NULL, 0) != NV_OK)
         goto fail;
      bound_subc[1] = dev->pdev->props.cls_compute;
   }
   if (engine_mask & NVOPEN_CHAN_ENGINE_M2MF) {
      NvHandle h = alloc_handle(dev);
      if (rm_alloc(dev->ctl_fd, dev->hClient, chan->hChan, &h,
                   dev->pdev->props.cls_m2mf, NULL, 0) != NV_OK)
         goto fail;
      bound_subc[2] = dev->pdev->props.cls_m2mf;
   }
   if (engine_mask & NVOPEN_CHAN_ENGINE_2D) {
      NvHandle h = alloc_handle(dev);
      if (rm_alloc(dev->ctl_fd, dev->hClient, chan->hChan, &h,
                   dev->pdev->props.cls_eng2d, NULL, 0) != NV_OK)
         goto fail;
      bound_subc[3] = dev->pdev->props.cls_eng2d;
   }
   if (engine_mask & NVOPEN_CHAN_ENGINE_COPY) {
      uint32_t copy_eng = pure_copy ? chan_engine_type : dev->pdev->gr_ce_runq0;
      if (!copy_eng)
         copy_eng = dev->pdev->ce_engine;
      NvHandle h = alloc_handle(dev);
      NVB0B5_ALLOCATION_PARAMETERS cp = {
         .version = NVB0B5_ALLOCATION_PARAMETERS_VERSION_1,
         .engineType = copy_eng,
      };
      if (rm_alloc(dev->ctl_fd, dev->hClient, chan->hChan, &h,
                   dev->pdev->props.cls_copy, &cp, sizeof(cp)) != NV_OK)
         goto fail;
      bound_subc[4] = dev->pdev->props.cls_copy;
   }

   /* Bind per-TSG ZCULL context-switch save/restore buffer on 3D channels */
   if ((engine_mask & NVOPEN_CHAN_ENGINE_3D) && dev->pdev->props.has_zcull_info) {
      NV0080_CTRL_FIFO_GET_ENGINE_CONTEXT_PROPERTIES_PARAMS zp = {
         .engineId = NV0080_CTRL_FIFO_GET_ENGINE_CONTEXT_PROPERTIES_ENGINE_ID_GRAPHICS_ZCULL,
      };
      if (rm_control(dev->ctl_fd, dev->hClient, dev->hDevice,
                     NV0080_CTRL_CMD_FIFO_GET_ENGINE_CONTEXT_PROPERTIES,
                     &zp, sizeof(zp)) == NV_OK && zp.size > 0) {
         uint64_t zalign = zp.alignment > 65536u ? zp.alignment : 65536u;
         uint64_t zsize = ((uint64_t)zp.size + zalign - 1ULL) & ~(zalign - 1ULL);
         uint64_t zva = alloc_internal_va(dev, zsize + zalign);
         if (zva) {
            zva = (zva + zalign - 1ULL) & ~(zalign - 1ULL);
            if (nvopen_va_alloc(dev, zva, zsize, 65536, true, false,
                              &chan->hZcullVA, &zva) == 0 &&
                alloc_phys_mem(dev, zsize, zalign, true /* vram */, false, false,
                               NULL, NULL, &chan->hZcullMem) == 0) {
               uint64_t zmapped = zva;
               if (rm_map_gpu(dev->ctl_fd, dev->hClient, dev->hDevice,
                              chan->hZcullVA, chan->hZcullMem, 0, zsize,
                              DRF_DEF(OS46, _FLAGS, _ACCESS, _READ_WRITE) |
                              DRF_DEF(OS46, _FLAGS, _DMA_OFFSET_FIXED, _TRUE),
                              0, &zmapped) == NV_OK) {
                  NV2080_CTRL_GR_CTXSW_ZCULL_BIND_PARAMS zb = {
                     .hClient = dev->hClient,
                     .hChannel = chan->hTSG,
                     .vMemPtr = zmapped,
                     .zcullMode = NV2080_CTRL_CTXSW_ZCULL_MODE_SEPARATE_BUFFER,
                  };
                  if (rm_control(dev->ctl_fd, dev->hClient, dev->hSubDev,
                                 NV2080_CTRL_CMD_GR_CTXSW_ZCULL_BIND,
                                 &zb, sizeof(zb)) != NV_OK) {
                     zb.hChannel = chan->hChan;
                     (void)rm_control(dev->ctl_fd, dev->hClient, dev->hSubDev,
                                      NV2080_CTRL_CMD_GR_CTXSW_ZCULL_BIND,
                                      &zb, sizeof(zb));
                  }
               }
            }
         }
      }
   }

   NVA06C_CTRL_GPFIFO_SCHEDULE_PARAMS tsch = { .bEnable = NV_TRUE };
   if (rm_control(dev->ctl_fd, dev->hClient, chan->hTSG,
                  NVA06C_CTRL_CMD_GPFIFO_SCHEDULE, &tsch, sizeof(tsch)) != NV_OK)
      goto fail;

   if (engine_mask & NVOPEN_CHAN_ENGINE_COMPUTE) {
      NV2080_CTRL_GR_SET_CTXSW_PREEMPTION_MODE_PARAMS pm = {
         .flags = DRF_DEF(2080_CTRL_GR, _SET_CTXSW_PREEMPTION_MODE_FLAGS, _CILP, _SET),
         .hChannel = chan->hTSG,
         .cilpPreemptMode = NV2080_CTRL_SET_CTXSW_PREEMPTION_MODE_COMPUTE_CTA,
      };
      (void)rm_control(dev->ctl_fd, dev->hClient, dev->hSubDev,
                       NV2080_CTRL_CMD_GR_SET_CTXSW_PREEMPTION_MODE, &pm, sizeof(pm));
   }

   NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN_PARAMS tok = {0};
   if (rm_control(dev->ctl_fd, dev->hClient, chan->hChan,
                  NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN, &tok, sizeof(tok)) != NV_OK)
      goto fail;
   chan->work_submit_token = tok.workSubmitToken;

   NV_SEMAPHORE_SURFACE_CTRL_BIND_CHANNEL_PARAMS bind_ss = {
      .hChannel = chan->hChan,
      .numNotifyIndices = 2,
      .notifyIndices = {
         pure_copy ? (NV2080_NOTIFIERS_CE0 + (chan_engine_type - NV2080_ENGINE_TYPE_COPY0))
                   : NV2080_NOTIFIERS_GR0,
         NV2080_NOTIFIERS_FIFO_EVENT_MTHD,
      },
   };
   if (rm_control(dev->ctl_fd, dev->hClient, chan->hSemSurf,
                  NV_SEMAPHORE_SURFACE_CTRL_CMD_BIND_CHANNEL, &bind_ss, sizeof(bind_ss)) != NV_OK) {
      bind_ss.numNotifyIndices = 1;
      bind_ss.notifyIndices[0] = NV2080_NOTIFIERS_FIFO_EVENT_MTHD;
      (void)rm_control(dev->ctl_fd, dev->hClient, chan->hSemSurf,
                       NV_SEMAPHORE_SURFACE_CTRL_CMD_BIND_CHANNEL, &bind_ss, sizeof(bind_ss));
   }
   chan->semsurf_bound = true;

   uint64_t init_va = 0;
   uint32_t *pb = chan_alloc_ctrl_pb_locked(chan, 24, &init_va);
   uint32_t dw = 0;
   for (int s = 0; s < 5; s++) {
      if (bound_subc[s]) {
         pb[dw++] = pkhdr_inc(s, 0x0000, 1);
         pb[dw++] = bound_subc[s];
      }
   }
   uint64_t s0_va = chan_slot0_va(chan);
   uint64_t init_seq = __atomic_add_fetch(&chan->sig_seq, 1ULL, __ATOMIC_ACQ_REL);
   pb[dw++] = pkhdr_inc(0, 0x005c, 5);
   pb[dw++] = (uint32_t)s0_va;
   pb[dw++] = (uint32_t)(s0_va >> 32);
   pb[dw++] = (uint32_t)init_seq;
   pb[dw++] = (uint32_t)(init_seq >> 32);
   pb[dw++] = 1u | (1u << 20) | (1u << 24); /* RELEASE | WFI_EN | 64BIT */
   pb[dw++] = pkhdr_immd(0, 0x0020, 0);     /* NON_STALL_INTERRUPT */

   chan_write_gp_entry_locked(chan, init_va, dw * 4u, false, false);
   chan_kickoff_locked(chan);

   for (int spin = 0; spin < 50000 && *chan_slot0_ptr(chan) < init_seq; spin++) {
      if (chan_has_error(chan))
         goto fail;
      struct timespec ts = { .tv_sec = 0, .tv_nsec = 50000 };
      nanosleep(&ts, NULL);
   }
   if (*chan_slot0_ptr(chan) < init_seq)
      goto fail;

   if (guard_hi)
      nvopen_va_free(dev, guard_hi);
   if (guard_lo)
      nvopen_va_free(dev, guard_lo);

   pthread_mutex_lock(&dev->chan_list_mtx);
   if (dev->active_chan_count < NVOPEN_MAX_ACTIVE_CHANS)
      dev->active_chans[dev->active_chan_count++] = chan;
   pthread_mutex_unlock(&dev->chan_list_mtx);

   *chan_out = chan;
   return 0;

fail:
   if (guard_hi)
      nvopen_va_free(dev, guard_hi);
   if (guard_lo)
      nvopen_va_free(dev, guard_lo);
   nvopen_chan_destroy(chan);
   return -EINVAL;
}

void
nvopen_chan_destroy(struct nvopen_chan *chan)
{
   if (!chan)
      return;

   struct nvopen_dev *dev = chan->dev;
   pthread_mutex_lock(&dev->chan_list_mtx);
   for (uint32_t i = 0; i < dev->active_chan_count; i++) {
      if (dev->active_chans[i] == chan) {
         dev->active_chans[i] = dev->active_chans[--dev->active_chan_count];
         break;
      }
   }
   pthread_mutex_unlock(&dev->chan_list_mtx);

   if (chan->semsurf_bound && chan->hSemSurf && chan->hChan) {
      NV_SEMAPHORE_SURFACE_CTRL_UNBIND_CHANNEL_PARAMS ub = { .hChannel = chan->hChan };
      rm_control(dev->ctl_fd, dev->hClient, chan->hSemSurf,
                 NV_SEMAPHORE_SURFACE_CTRL_CMD_UNBIND_CHANNEL, &ub, sizeof(ub));
   }
   if (chan->sync_syncobj)
      drmSyncobjDestroy(dev->drm_fd, chan->sync_syncobj);
   if (chan->wait_fctx_handle)
      drmCloseBufferHandle(dev->drm_fd, chan->wait_fctx_handle);
   if (chan->sig_fctx_handle)
      drmCloseBufferHandle(dev->drm_fd, chan->sig_fctx_handle);
   if (chan->userd_cpu)
      rm_unmap_cpu(dev->ctl_fd, dev->hClient, dev->hSubDev, chan->hUserd,
                   (void *)chan->userd_cpu, 4096);
   if (chan->hChan)
      rm_free(dev->ctl_fd, dev->hClient, chan->hTSG, chan->hChan);
   if (chan->hShare)
      rm_free(dev->ctl_fd, dev->hClient, chan->hTSG, chan->hShare);
   if (chan->hUserd)
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hUserd);
   if (chan->hSemSurf)
      rm_free(dev->ctl_fd, dev->hClient, dev->hSubDev, chan->hSemSurf);
   if (chan->sem_cpu)
      rm_unmap_cpu(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hSemMem, chan->sem_cpu, 4096);
   if (chan->hSemMem)
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hSemMem);
   if (chan->ring_cpu)
      rm_unmap_cpu(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hRingMem,
                   chan->ring_cpu, NVOPEN_RING_ALLOC_B);
   if (chan->hRingMem)
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hRingMem);
   if (chan->hRingVA)
      nvopen_va_free(dev, chan->hRingVA);
   if (chan->hTSG)
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hTSG);
   if (chan->hZcullMem)
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hZcullMem);
   if (chan->hZcullVA)
      nvopen_va_free(dev, chan->hZcullVA);
   if (chan->hErrCtx)
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hErrCtx);
   if (chan->err_cpu)
      rm_unmap_cpu(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hErrMem, chan->err_cpu, 4096);
   if (chan->hErrMem)
      rm_free(dev->ctl_fd, dev->hClient, dev->hDevice, chan->hErrMem);
   if (chan->hErrVA)
      nvopen_va_free(dev, chan->hErrVA);
   pthread_mutex_destroy(&chan->mtx);
   free(chan);
}

static int
chan_export_sig_to_syncobj_locked(struct nvopen_chan *chan, uint64_t sig_val,
                                  uint32_t syncobj_handle, uint64_t timeline_point)
{
   struct nvopen_dev *dev = chan->dev;
   if (timeline_point > 0) {
      struct drm_nvidia_semsurf_export_to_syncobj_point_params exp = {
         .fence_context_handle = chan->sig_fctx_handle,
         .syncobj_handle = syncobj_handle,
         .wait_value = sig_val,
         .syncobj_point = timeline_point,
      };
      if (drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_SEMSURF_EXPORT_TO_SYNCOBJ_POINT, &exp) < 0)
         return -errno;
      return 0;
   }

   struct drm_nvidia_semsurf_fence_create_params fc = {
      .fence_context_handle = chan->sig_fctx_handle,
      .timeout_value_ms = 5000,
      .wait_value = sig_val,
      .fd = -1,
   };
   if (drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_SEMSURF_FENCE_CREATE, &fc) < 0)
      return -errno;

   int ret = drmSyncobjImportSyncFile(dev->drm_fd, syncobj_handle, fc.fd);
   int saved_errno = errno;
   close(fc.fd);
   return ret < 0 ? -saved_errno : 0;
}

int
nvopen_chan_submit(struct nvopen_chan *chan,
                 const struct nvopen_push_seg *pushes,
                 uint32_t push_count,
                 const struct nvopen_sync_op *waits,
                 uint32_t wait_count,
                 const struct nvopen_sync_op *signals,
                 uint32_t signal_count)
{
   if (push_count == 0 && wait_count == 0 && signal_count == 0)
      return 0;

   struct nvopen_dev *dev = chan->dev;
   pthread_mutex_lock(&chan->mtx);

   if (chan_has_error(chan)) {
      pthread_mutex_unlock(&chan->mtx);
      return -ENODEV;
   }

   int merged_sync_fd = -1;
   uint64_t post_wait_val = 0;

   for (uint32_t i = 0; i < wait_count; i++) {
      uint32_t h = waits[i].syncobj;
      uint64_t pt = waits[i].timeline_value;
      if (h == 0)
         continue;

      int ready = (pt > 0)
                  ? drmSyncobjTimelineWait(dev->drm_fd, &h, &pt, 1, 0, 0, NULL)
                  : drmSyncobjWait(dev->drm_fd, &h, 1, 0, 0, NULL);
      if (ready == 0)
         continue;

      struct drm_nvidia_syncobj_get_syncfd_params gs = {
         .syncobj_handle = h,
         .syncobj_point = pt,
         .fd = -1,
      };
      if (drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_SYNCOBJ_GET_SYNCFD, &gs) < 0) {
         int w = (pt > 0)
                 ? drmSyncobjTimelineWait(dev->drm_fd, &h, &pt, 1, INT64_MAX,
                                          DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE, NULL)
                 : drmSyncobjWait(dev->drm_fd, &h, 1, INT64_MAX,
                                  DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE, NULL);
         if (w != 0 ||
             drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_SYNCOBJ_GET_SYNCFD, &gs) < 0) {
            int err = -errno;
            if (merged_sync_fd >= 0)
               close(merged_sync_fd);
            pthread_mutex_unlock(&chan->mtx);
            return err ? err : -EINVAL;
         }
      }

      if (merged_sync_fd < 0) {
         merged_sync_fd = gs.fd;
      } else {
         struct sync_merge_data md = {
            .name = "nvk-nvopen",
            .fd2 = gs.fd,
            .fence = -1,
         };
         if (ioctl(merged_sync_fd, SYNC_IOC_MERGE, &md) == 0 && md.fence >= 0) {
            close(merged_sync_fd);
            close(gs.fd);
            merged_sync_fd = md.fence;
         } else {
            uint64_t next_w = ++chan->wait_seq;
            struct drm_nvidia_semsurf_fence_wait_params sw = {
               .fence_context_handle = chan->wait_fctx_handle,
               .fd = merged_sync_fd,
               .pre_wait_value = next_w - 1u,
               .post_wait_value = next_w,
            };
            int rc = drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_SEMSURF_FENCE_WAIT, &sw);
            int saved_errno = errno;
            close(merged_sync_fd);
            if (rc < 0) {
               chan->wait_seq--;
               close(gs.fd);
               pthread_mutex_unlock(&chan->mtx);
               return -saved_errno;
            }
            post_wait_val = next_w;
            merged_sync_fd = gs.fd;
         }
      }
   }

   if (merged_sync_fd >= 0) {
      uint64_t next_w = ++chan->wait_seq;
      struct drm_nvidia_semsurf_fence_wait_params sw = {
         .fence_context_handle = chan->wait_fctx_handle,
         .fd = merged_sync_fd,
         .pre_wait_value = next_w - 1u,
         .post_wait_value = next_w,
      };
      int rc = drm_ioctl_retry(dev->drm_fd, DRM_IOCTL_NVIDIA_SEMSURF_FENCE_WAIT, &sw);
      int saved_errno = errno;
      close(merged_sync_fd);
      if (rc < 0) {
         chan->wait_seq--;
         pthread_mutex_unlock(&chan->mtx);
         return -saved_errno;
      }
      post_wait_val = next_w;
   }

   uint32_t needed_gp = (push_count + 4u) * 2u;
   int space_err = chan_ensure_space_locked(chan, needed_gp, 32u);
   if (space_err != 0) {
      pthread_mutex_unlock(&chan->mtx);
      return space_err;
   }
   const uint32_t batch_gp_start = chan->gp_put;
   const uint32_t batch_pb_start = chan->pb_dw_put;

   bool sync_wait_next_gp = false;
   if (post_wait_val > 0) {
      uint64_t acq_va = 0;
      uint64_t s1_va = chan_slot1_va(chan);
      uint32_t *pb = chan_alloc_ctrl_pb_locked(chan, 6, &acq_va);
      pb[0] = pkhdr_inc(0, 0x005c, 5);
      pb[1] = (uint32_t)s1_va;
      pb[2] = (uint32_t)(s1_va >> 32);
      pb[3] = (uint32_t)post_wait_val;
      pb[4] = (uint32_t)(post_wait_val >> 32);
      pb[5] = 2u | (1u << 12) | (1u << 24); /* ACQ_STRICT_GEQ | SWITCH_TSG_EN | 64BIT */
      chan_write_gp_entry_locked(chan, acq_va, 24u, false, false);
      sync_wait_next_gp = true;
   }

   for (uint32_t i = 0; i < push_count; i++) {
      if (pushes[i].size_B == 0)
         continue;
      bool no_pf = pushes[i].no_prefetch || sync_wait_next_gp;
      chan_write_gp_entry_locked(chan, pushes[i].addr, pushes[i].size_B,
                                 true /* LEVEL_SUBROUTINE */, no_pf);
      sync_wait_next_gp = false;
   }

   uint64_t sig_val = __atomic_add_fetch(&chan->sig_seq, 1ULL, __ATOMIC_ACQ_REL);
   for (uint32_t i = 0; i < signal_count; i++) {
      int err = chan_export_sig_to_syncobj_locked(chan, sig_val,
                                                  signals[i].syncobj,
                                                  signals[i].timeline_value);
      if (err != 0) {
         pthread_mutex_unlock(&chan->mtx);
         return err;
      }
   }

   uint64_t rel_va = 0;
   uint64_t s0_va = chan_slot0_va(chan);
   uint32_t *pb = chan_alloc_ctrl_pb_locked(chan, 16, &rel_va);
   uint32_t dw = 0;
   pb[dw++] = pkhdr_immd(0, 0x0078, 1u); /* WFI ALL */
   pb[dw++] = pkhdr_inc(0, 0x0028, 4);   /* MEM_OP_A..D: SYS_MEMBAR */
   pb[dw++] = 0;
   pb[dw++] = 0;
   pb[dw++] = 0;
   pb[dw++] = (5u << 27);
   pb[dw++] = pkhdr_inc(0, 0x005c, 5);   /* SEM_RELEASE 64BIT */
   pb[dw++] = (uint32_t)s0_va;
   pb[dw++] = (uint32_t)(s0_va >> 32);
   pb[dw++] = (uint32_t)sig_val;
   pb[dw++] = (uint32_t)(sig_val >> 32);
   pb[dw++] = 1u | (1u << 24);
   pb[dw++] = pkhdr_immd(0, 0x0020, 0);  /* NON_STALL_INTERRUPT */

   chan_write_gp_entry_locked(chan, rel_va, dw * 4u, false, sync_wait_next_gp);

   chan->inflight[chan->inflight_tail] = (struct nvopen_inflight) {
      .sig_seq = sig_val,
      .gp_start = batch_gp_start,
      .pb_dw_start = batch_pb_start,
   };
   chan->inflight_tail = (chan->inflight_tail + 1u) % NVOPEN_TRACK_SLOTS;

   chan_kickoff_locked(chan);
   pthread_mutex_unlock(&chan->mtx);
   return 0;
}

int
nvopen_chan_sync(struct nvopen_chan *chan)
{
   pthread_mutex_lock(&chan->mtx);
   uint64_t target = chan->sig_seq;
   if (*chan_slot0_ptr(chan) >= target) {
      bool err = chan_has_error(chan);
      pthread_mutex_unlock(&chan->mtx);
      return err ? -ENODEV : 0;
   }

   int err = chan_export_sig_to_syncobj_locked(chan, target, chan->sync_syncobj, 0);
   uint32_t syncobj = chan->sync_syncobj;
   pthread_mutex_unlock(&chan->mtx);

   if (err == 0) {
      if (drmSyncobjWait(chan->dev->drm_fd, &syncobj, 1, INT64_MAX, 0, NULL) != 0)
         return -errno;
   } else {
      while (*chan_slot0_ptr(chan) < target) {
         if (chan_has_error(chan))
            return -ENODEV;
         struct timespec ts = { .tv_sec = 0, .tv_nsec = 100000 };
         nanosleep(&ts, NULL);
      }
   }

   return chan_has_error(chan) ? -ENODEV : 0;
}
