/*
 * Copyright 2025 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "amd_pps_perf.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <strings.h>
#include <xf86drm.h>
#include <sys/mman.h>
#include <inttypes.h>
#include <unistd.h>
#include <pthread.h>

#include "util/os_file.h"
#include "util/bitscan.h"
#include "util/u_math.h"
#include "util/u_memory.h"
#include "ac_surface.h"

AMDPerf::AMDPerf()
{
}

AMDPerf::~AMDPerf()
{
}

bool AMDPerf::is_dev_initialized()
{
   return dev != NULL;
}

bool AMDPerf::amd_perf_init(int drm_fd, bool is_virtio)
{
   bool ret;
   info.is_virtio = is_virtio;

   ret = amdgpu_device_create(drm_fd);
   if (!ret)
      return false;

   ret = amdgpu_ctx_create();
   if (ret)
      goto error_ctx_create;

   ret = amdgpu_dev_info_init(drm_fd);
   if (!ret)
      goto error_info_init;

   return true;

error_info_init:
   amdgpu_ctx_destroy();
error_ctx_create:
   amdgpu_device_destroy();
   return false;
}

void AMDPerf::amd_perf_destroy()
{
   amdgpu_ctx_destroy();
   amdgpu_device_destroy();
}

bool AMDPerf::amdgpu_device_create(int drm_fd)
{
   int r = ac_drm_device_initialize(drm_fd, info.is_virtio, &drm_major, &drm_minor, &dev);
   if (r) {
      close(drm_fd);
      return false;
   }

   return true;
}

void AMDPerf::amdgpu_device_destroy()
{
   ac_drm_device_deinitialize(dev);
   dev = NULL;
}

bool AMDPerf::amdgpu_ctx_create()
{
   return ac_drm_cs_ctx_create2(dev, AMDGPU_CTX_PRIORITY_NORMAL, &ctx);
}

void AMDPerf::amdgpu_ctx_destroy()
{
   ac_drm_cs_ctx_free(dev, ctx);
}

bool AMDPerf::amdgpu_dev_info_init(int drm_fd)
{
   info.drm_major = drm_major;
   info.drm_minor = drm_minor;
   if (ac_query_gpu_info(drm_fd, dev, &info, true) != AC_QUERY_GPU_INFO_SUCCESS)
      return false;

   enum amd_ip_type ip_type;
   for (ip_type = AMD_IP_UVD; ip_type <= AMD_IP_VCN_ENC; ip_type = (enum amd_ip_type)(ip_type + 1))
      info.max_submitted_ibs[ip_type] = 1;

   info.ip[AMD_IP_SDMA].num_queues = MIN2(info.ip[AMD_IP_SDMA].num_queues, MAX_RINGS_PER_TYPE);
   info.ip[AMD_IP_COMPUTE].num_queues = MIN2(info.ip[AMD_IP_COMPUTE].num_queues, MAX_RINGS_PER_TYPE);

   return true;
}
