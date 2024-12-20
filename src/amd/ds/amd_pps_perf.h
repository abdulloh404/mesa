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

#define PPS_BO_PRIORITY_CS 31

enum { MAX_RINGS_PER_TYPE = 8 };

enum radeon_bo_flag {
   RADEON_FLAG_GTT_WC = (1 << 0),
   RADEON_FLAG_CPU_ACCESS = (1 << 1),
   RADEON_FLAG_NO_CPU_ACCESS = (1 << 2),
   RADEON_FLAG_VIRTUAL = (1 << 3),
   RADEON_FLAG_VA_UNCACHED = (1 << 4),
   RADEON_FLAG_IMPLICIT_SYNC = (1 << 5),
   RADEON_FLAG_NO_INTERPROCESS_SHARING = (1 << 6),
   RADEON_FLAG_READ_ONLY = (1 << 7),
   RADEON_FLAG_32BIT = (1 << 8),
   RADEON_FLAG_PREFER_LOCAL_BO = (1 << 9),
   RADEON_FLAG_ZERO_VRAM = (1 << 10),
   RADEON_FLAG_REPLAYABLE = (1 << 11),
   RADEON_FLAG_DISCARDABLE = (1 << 12),
};

struct pps_amdgpu_map_range {
   uint64_t offset;
   uint64_t size;
   struct pps_amdgpu_bo *bo;
   uint64_t bo_offset;
};

struct radeon_bo {
   uint64_t va;
   uint64_t size;
   bool is_local;
   bool vram_no_cpu_access;
   bool use_global_list;
   uint32_t domain;
};

struct pps_amdgpu_bo {
   struct radeon_bo base;
   amdgpu_va_handle va_handle;
   bool is_virtual;
   uint8_t priority;

   struct {
      ac_drm_bo bo;
      uint32_t bo_handle;
      void *cpu_map;
   };
};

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
   int amdgpu_bo_create(uint64_t size, uint64_t alignment, uint32_t domain,
                        enum radeon_bo_flag flags, struct pps_amdgpu_bo **out_bo,
                        uint8_t priority);
   void amdgpu_bo_destroy(struct pps_amdgpu_bo *bo);
};
