/*
 * Copyright 2025 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_gpu_info.h"
#include "ac_linux_drm.h"
#include "amd_family.h"
#include <amdgpu.h>
#include "util/list.h"
#include "drm-uapi/amdgpu_drm.h"

enum { MAX_RINGS_PER_TYPE = 8 };

class AMDPerf
{
private:
   ac_drm_device *dev;
   struct radeon_info info;
   uint32_t drm_major, drm_minor;
   uint32_t ctx;

   bool amdgpu_device_create(int drm_fd);
   void amdgpu_device_destroy();
   bool amdgpu_ctx_create();
   void amdgpu_ctx_destroy();
   bool amdgpu_dev_info_init(int drm_fd);

public:
   AMDPerf();
   ~AMDPerf();
   bool is_dev_initialized();
   bool amd_perf_init(int drm_fd, bool is_virtio);
   void amd_perf_destroy();
};
