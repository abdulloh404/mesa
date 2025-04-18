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

void AMDPerf::set_pstate(bool set_peak)
{
   uint32_t current_pstate = 0;
   ac_drm_cs_ctx_stable_pstate(dev, ctx, AMDGPU_CTX_OP_SET_STABLE_PSTATE,
                               set_peak ? AMDGPU_CTX_STABLE_PSTATE_PEAK :
                               AMDGPU_CTX_STABLE_PSTATE_NONE, &current_pstate);
}

void AMDPerf::perfctr_submit(std::vector<uint32_t> *regs,
                             struct pps_amdgpu_bo *perfctr_bo,
                             struct pps_amdgpu_bo *sample_bo,
                             bool start, bool sample)
{
   struct radeon_cmdbuf *cmd = &cs->base;
   struct pps_amdgpu_bo *res_bos[2];
   int ret = 0;

   res_bos[0] = perfctr_bo;
   res_bos[1] = sample_bo;
   if (start)
      amdgpu_pc_begin_query(cmd, regs, perfctr_bo->base.va, sample_bo->base.va);
   else {
      if (sample)
         amdgpu_pc_sample(cmd, regs, perfctr_bo->base.va, sample_bo->base.va);
      else
         amdgpu_pc_end_query(cmd, regs, perfctr_bo->base.va, sample_bo->base.va);
   }

   while (cmd->cdw & 0xf)
      radeon_emit(cmd, PKT3_NOP_PAD);
   ret = amdgpu_cs_submit(&cmd, 1, res_bos, 2, 0, 0, 0);
   cmd->cdw = 0;
}

void AMDPerf::amdgpu_pc_sample(struct radeon_cmdbuf *cmd, std::vector<uint32_t> *regs,
                               uint64_t perfctr_va, uint64_t sample_va)
{
   uint64_t perf_ctr_va = perfctr_va + PERF_CTR_BO_FENCE_OFFSET;
   unsigned op = EVENT_TYPE(V_028A90_BOTTOM_OF_PIPE_TS) | EVENT_INDEX(5);
   unsigned sel = EOP_DST_SEL(EOP_DST_SEL_MEM) | EOP_DATA_SEL(EOP_DATA_SEL_VALUE_32BIT);
   sel |= EOP_INT_SEL(EOP_INT_SEL_SEND_DATA_AFTER_WR_CONFIRM);
   radeon_emit(cmd, PKT3(PKT3_RELEASE_MEM, 6, false));
   radeon_emit(cmd, op);
   radeon_emit(cmd, sel);
   radeon_emit(cmd, perf_ctr_va);
   radeon_emit(cmd, perf_ctr_va >> 32);
   radeon_emit(cmd, 1);
   radeon_emit(cmd, 0);
   radeon_emit(cmd, 0);

   //cp_wait_mem
   radeon_emit(cmd, PKT3(PKT3_WAIT_REG_MEM, 5, false));
   radeon_emit(cmd, WAIT_REG_MEM_EQUAL | WAIT_REG_MEM_MEM_SPACE(1));
   radeon_emit(cmd, perf_ctr_va);
   radeon_emit(cmd, perf_ctr_va >> 32);
   radeon_emit(cmd, 1);
   radeon_emit(cmd, 0xffffffff);
   radeon_emit(cmd, 4);

   amdgpu_pc_wait_idle(cmd);
   amdgpu_pc_stop_and_sample(cmd, regs, perfctr_va, sample_va, false);
   radeon_set_uconfig_reg(cmd, R_036020_CP_PERFMON_CNTL,
                          S_036020_PERFMON_STATE(V_036020_CP_PERFMON_STATE_DISABLE_AND_RESET));
   radeon_set_uconfig_reg(cmd, R_036020_CP_PERFMON_CNTL,
			  S_036020_PERFMON_STATE(V_036020_CP_PERFMON_STATE_START_COUNTING));
   radeon_emit_windowed_counters(cmd, true);
}

void AMDPerf::radeon_emit_select(struct radeon_cmdbuf *cmd, struct ac_pc_block *block,
                                 uint32_t count, std::vector<uint32_t> *regs, uint32_t offset)
{
   struct ac_pc_block_base *block_base = block->b->b;
   uint32_t idx;
   if (!block_base->select0)
      return;

   for (idx = 0; idx < count; ++idx)
      radeon_set_perfctr_reg(cmd, block_base->select0[idx], G_REG_SEL((*regs)[offset + idx]) | block_base->select_or);

   for (idx = 0; idx < block_base->num_spm_counters; idx++)
      radeon_set_uconfig_reg(cmd, block_base->select1[idx], 0);
}

void AMDPerf::amdgpu_pc_begin_query(struct radeon_cmdbuf *cmd, std::vector<uint32_t> *regs,
                                    uint64_t perfctr_va, uint64_t sample_va)
{
   uint64_t perf_ctr_va = perfctr_va + PERF_CTR_BO_FENCE_OFFSET;

   radeon_emit(cmd, PKT3(PKT3_WRITE_DATA, 3, 0));
   radeon_emit(cmd, (S_370_DST_SEL(V_370_MEM) | S_370_WR_CONFIRM(1) | S_370_ENGINE_SEL(V_370_ME)));
   radeon_emit(cmd, perf_ctr_va);       /* SRC_ADDR_LO [31:0] */
   radeon_emit(cmd, perf_ctr_va >> 32); /* SRC_ADDR_HI [31:0] */
   radeon_emit(cmd, 0);

   amdgpu_pc_wait_idle(cmd);

   radeon_set_uconfig_reg(cmd, R_036020_CP_PERFMON_CNTL,
                          S_036020_PERFMON_STATE(V_036020_CP_PERFMON_STATE_DISABLE_AND_RESET));
   radeon_emit_inhibit_clockgating(cmd, true);
   radeon_emit_spi_config_cntl(cmd, true);
   radeon_emit_perfctr_shaders(cmd, 0x7f);

   for (uint32_t i = 0; i < regs->size();) {
      enum ac_pc_gpu_block block = (enum ac_pc_gpu_block)G_REG_BLOCK((*regs)[i]);
      struct ac_pc_block *ac_block = ac_pc_get_block(&pc, block);
      uint32_t cnt = 1;
      while (cnt < regs->size() - i && block == G_REG_BLOCK((*regs)[i + cnt]))
         ++cnt;

      uint32_t pass_reg_cnt = MIN2(cnt, ac_block->b->b->num_counters);
      radeon_emit_select(cmd, ac_block, pass_reg_cnt, regs, i);
      i += cnt;
   }

   radeon_emit_instance(cmd, -1, -1);
   amdgpu_pc_stop_and_sample(cmd, regs, perfctr_va, sample_va, false);
   radeon_set_uconfig_reg(cmd, R_036020_CP_PERFMON_CNTL,
                          S_036020_PERFMON_STATE(V_036020_CP_PERFMON_STATE_START_COUNTING));
   radeon_emit_windowed_counters(cmd, true);

   return;
}

void AMDPerf::amdgpu_pc_end_query(struct radeon_cmdbuf *cmd, std::vector<uint32_t> *regs,
                                  uint64_t perfctr_va, uint64_t sample_va)
{
   uint64_t perf_ctr_va = perfctr_va + PERF_CTR_BO_FENCE_OFFSET;

   unsigned op = EVENT_TYPE(V_028A90_BOTTOM_OF_PIPE_TS) | EVENT_INDEX(5);
   unsigned sel = EOP_DST_SEL(EOP_DST_SEL_MEM) | EOP_DATA_SEL(EOP_DATA_SEL_VALUE_32BIT) |
                  EOP_INT_SEL(EOP_INT_SEL_SEND_DATA_AFTER_WR_CONFIRM);
   radeon_emit(cmd, PKT3(PKT3_RELEASE_MEM, 6, false));
   radeon_emit(cmd, op);
   radeon_emit(cmd, sel);
   radeon_emit(cmd, perf_ctr_va);
   radeon_emit(cmd, perf_ctr_va >> 32);
   radeon_emit(cmd, 1);
   radeon_emit(cmd, 0);
   radeon_emit(cmd, 0);

   //cp_wait_mem
   radeon_emit(cmd, PKT3(PKT3_WAIT_REG_MEM, 5, false));
   radeon_emit(cmd, WAIT_REG_MEM_EQUAL | WAIT_REG_MEM_MEM_SPACE(1));
   radeon_emit(cmd, perf_ctr_va);
   radeon_emit(cmd, perf_ctr_va >> 32);
   radeon_emit(cmd, 1);
   radeon_emit(cmd, 0xffffffff);
   radeon_emit(cmd, 4);

   amdgpu_pc_wait_idle(cmd);
   amdgpu_pc_stop_and_sample(cmd, regs, perfctr_va, sample_va, true);
   radeon_set_uconfig_reg(cmd, R_036020_CP_PERFMON_CNTL,
                          S_036020_PERFMON_STATE(V_036020_CP_PERFMON_STATE_DISABLE_AND_RESET));
   radeon_emit_spi_config_cntl(cmd, false);
   radeon_emit_inhibit_clockgating(cmd, false);
}

void AMDPerf::radeon_pc_sample_block(struct radeon_cmdbuf *cmd, struct ac_pc_block *block,
                                     uint32_t count, uint64_t va)
{
   uint32_t se_end = 1;
   if (block->b->b->flags & AC_PC_BLOCK_SE)
      se_end = info.max_se;

   for (uint32_t se = 0; se < se_end; ++se) {
      for (uint32_t instance = 0; instance < block->num_instances; ++instance) {
         radeon_emit_instance(cmd, se, instance);
         radeon_pc_emit_block_instance_read(cmd, block, count, va);
         va += sizeof(uint64_t) * 2;
      }
   }
}

void AMDPerf::radeon_pc_emit_block_instance_read(struct radeon_cmdbuf *cmd,
                                                 struct ac_pc_block *block,
                                                 uint32_t count, uint64_t va)
{
   struct ac_pc_block_base *block_base = block->b->b;
   uint32_t reg = block_base->counter0_lo;
   uint32_t reg_delta = 8;
   uint32_t num_instances = block->num_instances * ((block->b->b->flags & AC_PC_BLOCK_SE) ? info.max_se : 1);

   assert(block_base->select0);
   for (uint32_t idx = 0; idx < count; ++idx) {
      if (block_base->counters)
         reg = block_base->counters[idx];

      radeon_emit(cmd, PKT3(PKT3_COPY_DATA, 4, 0));
      radeon_emit(cmd, COPY_DATA_SRC_SEL(COPY_DATA_PERF) |
                       COPY_DATA_DST_SEL(COPY_DATA_TC_L2) |
                       COPY_DATA_WR_CONFIRM | COPY_DATA_COUNT_SEL); /* 64 bits */
      radeon_emit(cmd, reg >> 2);
      radeon_emit(cmd, 0);
      radeon_emit(cmd, va);
      radeon_emit(cmd, va >> 32);
      va += sizeof(uint64_t) * 2 * num_instances;
      reg += reg_delta;
   }
}

void AMDPerf::amdgpu_pc_stop_and_sample(struct radeon_cmdbuf *cmd,
                                        std::vector<uint32_t>*regs,
                                        uint64_t perfctr_va,
                                        uint64_t sample_va, bool end)
{
   uint64_t reg_va = sample_va + (end ? 8 : 0);

   radeon_emit(cmd, PKT3(PKT3_EVENT_WRITE, 0, 0));
   radeon_emit(cmd, EVENT_TYPE(V_028A90_PERFCOUNTER_SAMPLE) | EVENT_INDEX(0));

   amdgpu_pc_wait_idle(cmd);

   radeon_emit_instance(cmd, -1, -1);
   radeon_emit_windowed_counters(cmd, false);
   radeon_set_uconfig_reg(cmd, R_036020_CP_PERFMON_CNTL,
      S_036020_PERFMON_STATE(V_036020_CP_PERFMON_STATE_STOP_COUNTING) | S_036020_PERFMON_SAMPLE_ENABLE(1));

   for (uint32_t i = 0; i < regs->size();) {
      enum ac_pc_gpu_block block = (enum ac_pc_gpu_block)G_REG_BLOCK((*regs)[i]);
      struct ac_pc_block *ac_block = ac_pc_get_block(&pc, block);
      uint32_t cnt = 1;
      uint32_t num_instances = ac_block->num_instances * ((ac_block->b->b->flags & AC_PC_BLOCK_SE) ? info.max_se : 1);
      while (cnt < regs->size() - i && block == G_REG_BLOCK((*regs)[i + cnt]))
         ++cnt;

      uint32_t pass_reg_cnt = MIN2(cnt, ac_block->b->b->num_counters);
      radeon_pc_sample_block(cmd, ac_block, pass_reg_cnt, reg_va);

      i += cnt;
      reg_va += num_instances * sizeof(uint64_t) * 2 * cnt;
   }

   radeon_emit_instance(cmd, -1, -1);
}

void AMDPerf::amdgpu_pc_set_offset(std::vector<uint32_t> *regs,
                                   std::vector<uint32_t> *reg_offset)
{
   for (auto reg : *regs) {
      enum ac_pc_gpu_block block = (enum ac_pc_gpu_block)G_REG_BLOCK(reg);
      struct ac_pc_block *ac_block = ac_pc_get_block(&pc, block);
      unsigned num_instances = ac_block->num_instances * ((ac_block->b->b->flags & AC_PC_BLOCK_SE) ? info.max_se : 1);

      reg_offset->emplace_back(S_REG_OFFSET(offset) | S_REG_INSTANCES(num_instances));
      offset += sizeof(uint64_t) * 2 * num_instances;
   }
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
   offset = 0;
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

   if (!ac_init_perfcounters(&info, false, false, &pc))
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

void AMDPerf::amdgpu_pc_wait_idle(struct radeon_cmdbuf *cmd)
{
   radeon_emit(cmd, PKT3(PKT3_EVENT_WRITE, 0, 0));
   radeon_emit(cmd, EVENT_TYPE(V_028A90_CS_PARTIAL_FLUSH | EVENT_INDEX(4)));

   radeon_emit(cmd, PKT3(PKT3_ACQUIRE_MEM, info.gfx_level > GFX9 ? 6 : 5, 0));
   radeon_emit(cmd, 0);          /* CP_COHER_CNTL */
   radeon_emit(cmd, 0xffffffff); /* CP_COHER_SIZE */
   radeon_emit(cmd, 0xffffff);   /* CP_COHER_SIZE_HI */
   radeon_emit(cmd, 0);          /* CP_COHER_BASE */
   radeon_emit(cmd, 0);          /* CP_COHER_BASE_HI */
   radeon_emit(cmd, 0x0000000A); /* POLL_INTERVAL */

   if (info.gfx_level > GFX9)
      radeon_emit(cmd, 0);          /* GCR_CNTL */

   radeon_emit(cmd, PKT3(PKT3_PFP_SYNC_ME, 0, 0));
   radeon_emit(cmd, 0);
}

void AMDPerf::radeon_emit_inhibit_clockgating(struct radeon_cmdbuf *cmd, bool inhibit)
{
   if (info.gfx_level >= GFX11)
      return;

   if (info.gfx_level >= GFX10)
      radeon_set_uconfig_reg(cmd, R_037390_RLC_PERFMON_CLK_CNTL, S_037390_PERFMON_CLOCK_STATE(inhibit));
   else if (info.gfx_level >= GFX9)
      radeon_set_uconfig_reg(cmd, R_0372FC_RLC_PERFMON_CLK_CNTL, S_0372FC_PERFMON_CLOCK_STATE(inhibit));
}

void AMDPerf::radeon_emit_spi_config_cntl(struct radeon_cmdbuf *cmd, bool enable)
{
   if (info.gfx_level >= GFX9) {
      uint32_t spi_config_cntl = S_031100_GPR_WRITE_PRIORITY(0x2c688) |
                                 S_031100_EXP_PRIORITY_ORDER(3) |
                                 S_031100_ENABLE_SQG_TOP_EVENTS(enable) |
                                 S_031100_ENABLE_SQG_BOP_EVENTS(enable);
      if (info.gfx_level >= GFX10)
         spi_config_cntl |= S_031100_PS_PKR_PRIORITY_CNTL(3);

      radeon_set_uconfig_reg(cmd, R_031100_SPI_CONFIG_CNTL, spi_config_cntl);
   } else {
      radeon_emit(cmd, PKT3(PKT3_COPY_DATA, 4, 0));
      radeon_emit(cmd, COPY_DATA_SRC_SEL(COPY_DATA_IMM) | COPY_DATA_DST_SEL(COPY_DATA_PERF));
      radeon_emit(cmd, S_009100_ENABLE_SQG_TOP_EVENTS(enable) | S_009100_ENABLE_SQG_BOP_EVENTS(enable));
      radeon_emit(cmd, 0); /* unused */
      radeon_emit(cmd, R_009100_SPI_CONFIG_CNTL >> 2);
      radeon_emit(cmd, 0); /* unused */
   }
}

void AMDPerf::radeon_emit_perfctr_shaders(struct radeon_cmdbuf *cmd, unsigned shaders)
{
   radeon_set_uconfig_reg_seq(cmd, R_036780_SQ_PERFCOUNTER_CTRL, 2);
   radeon_emit(cmd, shaders & 0x7f);
   radeon_emit(cmd, 0xffffffff);
}

void AMDPerf::radeon_emit_instance(struct radeon_cmdbuf *cmd, int se, int instance)
{
   unsigned value = S_030800_SH_BROADCAST_WRITES(1);

   value |= (se >= 0) ? S_030800_SE_INDEX(se) : S_030800_SE_BROADCAST_WRITES(1);
   value |= (instance >= 0) ? S_030800_INSTANCE_INDEX(instance) : S_030800_INSTANCE_BROADCAST_WRITES(1);

   radeon_set_uconfig_reg(cmd, R_030800_GRBM_GFX_INDEX, value);
}

void AMDPerf::radeon_emit_windowed_counters(struct radeon_cmdbuf *cmd, bool enable)
{
   radeon_emit(cmd, PKT3(PKT3_EVENT_WRITE, 0, 0));
   radeon_emit(cmd, EVENT_TYPE(enable ? V_028A90_PERFCOUNTER_START : V_028A90_PERFCOUNTER_STOP) | EVENT_INDEX(0));
   radeon_set_sh_reg(cmd, R_00B82C_COMPUTE_PERFCOUNT_ENABLE, S_00B82C_PERFCOUNT_ENABLE(enable));
}

uint64_t AMDPerf::get_reg_num_simd()
{
   return info.num_simd_per_compute_unit * info.num_cu;
}

uint64_t AMDPerf::get_reg_cus()
{
   return info.num_cu;
}
