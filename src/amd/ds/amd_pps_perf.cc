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
#include "libdrm_amdgpu_loader.h"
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
   info.is_virtio = is_virtio;
   return true;
}

void AMDPerf::amd_perf_destroy()
{
}

