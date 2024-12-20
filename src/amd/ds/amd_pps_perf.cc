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

   return true;
}

void AMDPerf::amd_perf_destroy()
{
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

