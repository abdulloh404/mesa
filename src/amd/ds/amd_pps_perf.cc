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

int AMDPerf::amdgpu_bo_create(uint64_t size, uint64_t alignment,
                              uint32_t domain, enum radeon_bo_flag flags,
                              struct pps_amdgpu_bo **out_bo, uint8_t priority)
{
   int ret;
   void *data;
   uint32_t kms_handle = 0;
   uint64_t va = 0;
   ac_drm_bo buf_handle;
   amdgpu_va_handle va_handle;
   struct pps_amdgpu_bo *bo;
   struct amdgpu_bo_alloc_request request = {0};

   bo = CALLOC_STRUCT(pps_amdgpu_bo);
   if (!bo)
      return -1;

   unsigned virt_alignment = alignment;
   if (size >= info.pte_fragment_size)
      virt_alignment = MAX2(virt_alignment, info.pte_fragment_size);

   uint64_t va_flags = AMDGPU_VA_RANGE_HIGH |
                       (flags & RADEON_FLAG_32BIT ? AMDGPU_VA_RANGE_32_BIT : 0) |
                       (flags & RADEON_FLAG_REPLAYABLE ? AMDGPU_VA_RANGE_REPLAYABLE : 0);
   ret = ac_drm_va_range_alloc(dev, amdgpu_gpu_va_range_general, size,
                               virt_alignment, 0, &va, &va_handle, va_flags);
   if (ret)
      goto error_va_alloc;

   bo->base.va = va;
   bo->base.size = size;
   bo->va_handle = va_handle;
   bo->is_virtual = !!(flags & RADEON_FLAG_VIRTUAL);

   request.alloc_size = size;
   request.phys_alignment = alignment;
   if (domain & AMDGPU_GEM_DOMAIN_VRAM) {
      request.preferred_heap |= AMDGPU_GEM_DOMAIN_VRAM;
      request.preferred_heap |= AMDGPU_GEM_DOMAIN_GTT;
   }

   if (domain & AMDGPU_GEM_DOMAIN_GTT)
      request.preferred_heap |= AMDGPU_GEM_DOMAIN_GTT;

   request.flags |= AMDGPU_GEM_CREATE_CPU_ACCESS_REQUIRED;
   if (flags & RADEON_FLAG_GTT_WC)
      request.flags |= AMDGPU_GEM_CREATE_CPU_GTT_USWC;

   ret = ac_drm_bo_alloc(dev, &request, &buf_handle);
   if (ret) {
      fprintf(stderr, "amd/pps: Failed to allocate a buffer:\n");
      fprintf(stderr, "amd/pps:    size      : %" PRIu64 " bytes\n", size);
      fprintf(stderr, "amd/pps:    alignment : %" PRIu64 " bytes\n", alignment);
      fprintf(stderr, "amd/pps:    domains   : %" PRIu32 "\n", domain);
      goto error_bo_alloc;
   }

   ret = ac_drm_bo_export(dev, buf_handle, amdgpu_bo_handle_type_kms, &kms_handle);
   assert (!ret);

   va_flags = AMDGPU_VM_PAGE_WRITEABLE | AMDGPU_VM_PAGE_READABLE | AMDGPU_VM_PAGE_EXECUTABLE;
   size = align64(size, getpagesize());

   ret = ac_drm_bo_va_op_raw(dev, kms_handle, 0, size, va, va_flags, AMDGPU_VA_OP_MAP);
   if (ret)
      goto error_va_map;

   ret = ac_drm_bo_cpu_map(dev, buf_handle, &data);
   if (ret)
      goto error_va_map;

   bo->bo = buf_handle;
   bo->bo_handle = kms_handle;
   bo->base.domain = domain;
   bo->base.use_global_list = false;
   bo->priority = priority;
   bo->cpu_map = (uint8_t *)data;

   *out_bo = bo;

   return ret;

error_va_map:
   ac_drm_bo_free(dev, buf_handle);
error_bo_alloc:
   ac_drm_va_range_free(bo->va_handle);
error_va_alloc:
   FREE(bo);
   return ret;
}

void AMDPerf::amdgpu_bo_destroy(struct pps_amdgpu_bo *bo)
{
   if (bo->cpu_map) {
      ac_drm_bo_cpu_unmap(dev, bo->bo);
      bo->cpu_map = NULL;
   }

   uint64_t ib_size = align64(bo->base.size, getpagesize());
   uint64_t flags = AMDGPU_VM_PAGE_WRITEABLE | AMDGPU_VM_PAGE_READABLE | AMDGPU_VM_PAGE_EXECUTABLE;

   ac_drm_bo_va_op_raw(dev, bo->bo_handle, 0, ib_size, bo->base.va, flags, AMDGPU_VA_OP_UNMAP);
   ac_drm_bo_free(dev, bo->bo);
   ac_drm_va_range_free(bo->va_handle);
   FREE(bo);
}
