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
#include "util/os_time.h"
#include "ac_surface.h"
#include "sid.h"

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

int AMDPerf::amdgpu_cs_submit(struct radeon_cmdbuf **cmds, uint32_t cmd_cnt,
                              struct pps_amdgpu_bo **res_bos, uint32_t res_cnt,
                              uint32_t ip_inst, uint32_t ring, uint64_t flags)
{
   struct drm_amdgpu_bo_list_entry *handles = NULL;
   struct drm_amdgpu_cs_chunk_data *chunk_datas;
   struct drm_amdgpu_bo_list_in bo_list_in;
   struct drm_amdgpu_cs_chunk *chunks;
   uint32_t num_chunks = cmd_cnt + 1;
   uint64_t seq_no;
   int ret = 0;

   chunks = (struct drm_amdgpu_cs_chunk *)malloc(sizeof(chunks[0]) * num_chunks);

   if (!chunks) {
      ret = -1;
      goto error_chunks;
   }

   chunk_datas = (struct drm_amdgpu_cs_chunk_data *)malloc(sizeof(chunk_datas[0]) * cmd_cnt);
   if (!chunk_datas) {
      ret = -1;
      goto error_datas;
   }

   for (unsigned i = 0; i < cmd_cnt; i++) {
      chunk_datas[i].ib_data._pad = 0;
      chunk_datas[i].ib_data.va_start = cmds[i]->vmc_addr;
      chunk_datas[i].ib_data.ib_bytes = cmds[i]->cdw * 4;
      chunk_datas[i].ib_data.ip_type = cs->ib.ip_type;
      chunk_datas[i].ib_data.ip_instance = ip_inst;
      chunk_datas[i].ib_data.ring = ring;
      chunk_datas[i].ib_data.flags = flags;

      chunks[i].chunk_id = AMDGPU_CHUNK_ID_IB;
      chunks[i].length_dw = sizeof(struct drm_amdgpu_cs_chunk_ib) / 4;
      chunks[i].chunk_data = (uint64_t)(uintptr_t)&chunk_datas[i];
   }

   handles = (struct drm_amdgpu_bo_list_entry *)malloc(sizeof(handles[0]) * res_cnt);
   if (!handles) {
      ret = -1;
      goto error_handles;
   }

   for (unsigned i = 0; i < res_cnt; i++) {
      handles[i].bo_handle = res_bos[i]->bo_handle;
      handles[i].bo_priority = res_bos[i]->priority;
   }

   bo_list_in.operation = ~0;
   bo_list_in.list_handle = ~0;
   bo_list_in.bo_number = res_cnt;
   bo_list_in.bo_info_size = sizeof(struct drm_amdgpu_bo_list_entry);
   bo_list_in.bo_info_ptr = (uint64_t)(uintptr_t)handles;
   chunks[cmd_cnt].chunk_id = AMDGPU_CHUNK_ID_BO_HANDLES;
   chunks[cmd_cnt].length_dw = sizeof(struct drm_amdgpu_bo_list_in) / 4;
   chunks[cmd_cnt].chunk_data = (uintptr_t)&bo_list_in;

   do {
      if (ret == -ENOMEM)
         os_time_sleep(1000);

      ret = ac_drm_cs_submit_raw2(dev, ctx, 0, num_chunks, chunks, &seq_no);
   } while (ret == -ENOMEM);

   if (ret) {
      goto error_cs;
   }

   ret = amdgpu_device_fence_wait(ip_inst, ring, seq_no);

error_cs:
   free(handles);
error_handles:
   free(chunk_datas);
error_datas:
   free(chunks);
error_chunks:
   return ret;
}

int AMDPerf::amdgpu_device_fence_wait(unsigned ip_inst, unsigned ring, uint64_t seq_no)
{
   uint32_t expired;

   return ac_drm_cs_query_fence_status(dev, ctx, cs->ib.ip_type, ip_inst, ring,
                                       seq_no, AMDGPU_TIMEOUT_INFINITE, 0, &expired);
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

   ret = amdgpu_cs_create(AMD_IP_GFX);
   if (!ret)
      goto error_cs_create;

   return true;

error_cs_create:
error_info_init:
   amdgpu_ctx_destroy();
error_ctx_create:
   amdgpu_device_destroy();
   return false;
}

void AMDPerf::amd_perf_destroy()
{
   amdgpu_cs_destroy();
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

uint32_t AMDPerf::amdgpu_cs_get_initial_size(enum amd_ip_type ip_type)
{
   const uint32_t ib_alignment = info.ip[ip_type].ib_alignment;
   assert(util_is_power_of_two_nonzero(ib_alignment));
   return align(20 * 1024 * 4, ib_alignment);
}

int AMDPerf::amdgpu_cs_get_new_ib(uint32_t ib_size)
{
   uint32_t domain = AMDGPU_GEM_DOMAIN_GTT;
   const enum radeon_bo_flag gtt_wc_flag = RADEON_FLAG_GTT_WC;
   const enum radeon_bo_flag flags = (enum radeon_bo_flag)(RADEON_FLAG_CPU_ACCESS |
      RADEON_FLAG_NO_INTERPROCESS_SHARING | RADEON_FLAG_READ_ONLY | gtt_wc_flag);
   struct pps_amdgpu_bo *bo;
   int ret;
   cs->ib_buffer = NULL;
   ret = amdgpu_bo_create(ib_size, info.ip[cs->hw_ip].ib_alignment, domain, flags, &bo, PPS_BO_PRIORITY_CS);
   if(ret) {
      return -1;
   }

   cs->ib_buffer = &bo->base;
   cs->ib_mapped = (uint8_t *)bo->cpu_map;
   if (!cs->ib_mapped) {
      amdgpu_bo_destroy(bo);
      return -1;
   }

   cs->ib.ib_mc_address = bo->base.va;
   cs->base.buf = (uint32_t *)cs->ib_mapped;
   cs->base.vmc_addr = bo->base.va;
   cs->base.cdw = 0;
   cs->base.reserved_dw = ib_size / 4 - 4;
   cs->base.max_dw = ib_size / 4 - 4;
   cs->ib.size = 0;
   cs->ib.ip_type = (enum amd_ip_type)cs->hw_ip;

   return 0;
}

bool AMDPerf::amdgpu_cs_create(enum amd_ip_type ip_type)
{
   uint32_t ib_size = amdgpu_cs_get_initial_size(ip_type);
   cs = (struct pps_amdgpu_cs *)calloc(1, sizeof(struct pps_amdgpu_cs));
   if (!cs)
      return false;

   cs->hw_ip = ip_type;
   int ret = amdgpu_cs_get_new_ib(ib_size);
   if (ret) {
      free(cs);
      cs = NULL;
      return false;
   }
   return true;
}

void AMDPerf::amdgpu_cs_destroy()
{
   struct pps_amdgpu_bo *bo;
   if (cs->ib_buffer) {
      bo = (struct pps_amdgpu_bo *)cs->ib_buffer;
      amdgpu_bo_destroy(bo);
   }

   free(cs);
   cs = NULL;
}
