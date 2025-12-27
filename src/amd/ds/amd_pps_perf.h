/*
 * Copyright 2025 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_gpu_info.h"
#include "ac_linux_drm.h"
#include "ac_perfcounter.h"
#include "amd_family.h"
#include <amdgpu.h>
#include <vector>
#include "util/list.h"
#include "drm-uapi/amdgpu_drm.h"

#define PPS_BO_PRIORITY_CS 31
#define PPS_BO_PRIORITY_UPLOAD_BUFFER 30

#define PERF_CTR_MAX_PASSES 512

#define PPS_PERF_CTR_MAX_DESC_SIZE 256
#define PERF_CTR_BO_PASS_OFFSET 16
#define PERF_CTR_BO_FENCE_OFFSET 8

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

struct radeon_cmdbuf {
   uint64_t cdw;
   uint64_t max_dw;
   uint64_t reserved_dw;
   uint32_t *buf;
   uint64_t vmc_addr;
};

struct pps_amdgpu_cs_info {
   int64_t flag;
   uint64_t ib_mc_address;
   uint32_t size;
   enum amd_ip_type ip_type;
};

struct pps_amdgpu_ib {
   struct radeon_bo *bo;
   unsigned offset;
   unsigned cdw;
   bool is_external;
};

struct pps_amdgpu_cs {
   struct radeon_cmdbuf base;
   struct radeon_bo *ib_buffer;
   struct pps_amdgpu_cs_info ib;
   uint8_t *ib_mapped;
   unsigned hw_ip;
};

enum amdgpu_pps_perfcounter_op {
   AMDGPU_PPS_PC_OP_SUM,
   AMDGPU_PPS_PC_OP_MAX,
   AMDGPU_PPS_PC_OP_RATIO_DIVSCALE,
   AMDGPU_PPS_PC_OP_REVERSE_RATIO,
   AMDGPU_PPS_PC_OP_SUM_WEIGHTED_4,
   AMDGPU_PPS_PC_OP_DELTA_WEIGHTED_4,
};

#define CTR(block, ctr) (S_REG_BLOCK(block) | S_REG_SEL(ctr))
#define CONSTANT(v)     (S_REG_CONSTANT(1) | (uint32_t)(v))

#define S_REG_SEL(x)   ((x)&0xFFFF)
#define G_REG_SEL(x)   ((x)&0xFFFF)
#define S_REG_BLOCK(x) ((x) << 16)
#define G_REG_BLOCK(x) (((x) >> 16) & 0x7FFF)

#define S_REG_OFFSET(x)    ((x)&0xFFFF)
#define G_REG_OFFSET(x)    ((x)&0xFFFF)
#define S_REG_INSTANCES(x) ((x) << 16)
#define G_REG_INSTANCES(x) (((x) >> 16) & 0x7FFF)
#define S_REG_CONSTANT(x)  ((x) << 31)
#define G_REG_CONSTANT(x)  ((x) >> 31)

enum {
   SQ_PERF_SEL_WAVES = CTR(SQ, 0x4),
   SQ_PERF_SEL_INSTS_ALL_EXEC_GFX10 = CTR(SQ, 0x31),
   SQ_PERF_SEL_INSTS_GDS_GFX10 = CTR(SQ, 0x37),
   SQ_PERF_SEL_INSTS_LDS_GFX10 = CTR(SQ, 0x3b),
   SQ_PERF_SEL_INSTS_SALU_GFX10 = CTR(SQ, 0x3c),
   SQ_PERF_SEL_INSTS_SMEM_GFX10 = CTR(SQ, 0x3d),
   SQ_PERF_SEL_INSTS_VALU_GFX10 = CTR(SQ, 0x40),
   SQ_PERF_SEL_INSTS_TEX_LOAD_GFX10 = CTR(SQ, 0x45),
   SQ_PERF_SEL_INSTS_TEX_STORE_GFX10 = CTR(SQ, 0x46),
   SQ_PERF_SEL_INST_CYCLES_VALU_GFX10 = CTR(SQ, 0x75),
   SQ_PERF_SEL_INSTS_ALL_GFX9 = CTR(SQ, 0x19),
   SQ_PERF_SEL_INSTS_SALU_GFX9 = CTR(SQ, 0x1e),
   SQ_PERF_SEL_INST_CYCLES_SALU_GFX9 = CTR(SQ, 0x54),
   SQ_PERF_SEL_INSTS_SMEM_GFX9 = CTR(SQ, 0x1f),
   SQ_PERF_SEL_INSTS_LDS_GFX9 = CTR(SQ, 0x22),
   SQ_PERF_SEL_INSTS_GDS_GFX9 = CTR(SQ, 0x23),
   SQ_PERF_SEL_THREAD_CYCLES_VALU_GFX9 = CTR(SQ, 0x55),
   SQ_PERF_SEL_ACTIVE_VALU_GFX9 = CTR(SQ, 0x47),
   SQ_PERF_SEL_INSTS_VALU_GFX9 = CTR(SQ, 0x1a),
};

enum {
   TCP_PERF_SEL_REQ_GFX10 = CTR(TCP, 0x9),
   TCP_PERF_SEL_REQ_MISS_GFX10 = CTR(TCP, 0x12),
   TCP_PERF_SEL_TCC_READ_REQ_GFX9 = CTR(TCP, 0x45),
   TCP_PERF_SEL_TCC_WRITE_REQ_GFX9 = CTR(TCP, 0x46),
   TCP_PERF_SEL_TOTAL_CACHE_ACCESSES_GFX9 = CTR(TCP, 0x3c),
};

enum {
   GL1C_PERF_SEL_REQ = CTR(GL1C, 0xe),
   GL1C_PERF_SEL_REQ_MISS = CTR(GL1C, 0x12),
};

enum {
   GL2C_PERF_SEL_REQ = CTR(GL2C, 0x3),
   GL2C_PERF_SEL_MISS_GFX10 = CTR(GL2C, 0x2b),
};

enum {
   CPF_PERF_SEL_CPF_STAT_BUSY_GFX10 = CTR(CPF, 0x18),
   CPF_PERF_SEL_CPF_STAT_BUSY_GFX9 = CTR(CPF, 0x17),
};

enum {
   TCC_PERF_SEL_HIT_GFX9 = CTR(TCC, 0x14),
   TCC_PERF_SEL_MISS_GFX9 = CTR(TCC, 0x16),
};

#define CTR_NUM_SIMD CONSTANT(info.num_simd_per_compute_unit * info.num_cu)

class AMDPerf
{
private:
   ac_drm_device *dev;
   struct radeon_info info;
   uint32_t drm_major, drm_minor;
   uint32_t ctx;
   struct pps_amdgpu_cs *cs = NULL;
   struct ac_perfcounters pc;
   uint32_t offset;

   bool amdgpu_device_create(int drm_fd);
   void amdgpu_device_destroy();
   bool amdgpu_ctx_create();
   void amdgpu_ctx_destroy();
   bool amdgpu_dev_info_init(int drm_fd);
   int amdgpu_cs_get_new_ib(uint32_t ib_size);
   int amdgpu_cs_find_buffer(struct pps_amdgpu_cs *cs, uint32_t bo);
   void amdgpu_cs_add_buffer(struct pps_amdgpu_cs *cs, uint32_t bo, uint8_t priority);
   bool amdgpu_cs_create(enum amd_ip_type ip_type);
   void amdgpu_cs_destroy();
   uint32_t amdgpu_cs_get_initial_size(enum amd_ip_type ip_type);
   int amdgpu_cs_submit(struct radeon_cmdbuf **cmds, uint32_t cmd_cnt,
                        struct pps_amdgpu_bo **res_bos, uint32_t res_cnt,
                        uint32_t ip_inst, uint32_t ring, uint64_t flags);
   int amdgpu_device_fence_wait(unsigned ip_inst, unsigned ring, uint64_t seq_no);
   void amdgpu_pc_wait_idle(struct radeon_cmdbuf *cmd);
   void amdgpu_pc_begin_query(struct radeon_cmdbuf *cmd, std::vector<uint32_t> *regs,
                              uint64_t perfctr_va, uint64_t sample_va);
   void amdgpu_pc_end_query(struct radeon_cmdbuf *cmd, std::vector<uint32_t> *regs,
                            uint64_t perfctr_va, uint64_t sample_va);
   void amdgpu_pc_sample(struct radeon_cmdbuf *cmd, std::vector<uint32_t> *regs,
                         uint64_t perfctr_va, uint64_t sample_va);
   void amdgpu_pc_stop_and_sample(struct radeon_cmdbuf *cmd, std::vector<uint32_t> *regs,
                                  uint64_t perfctr_va, uint64_t sample_va, bool end);
   void radeon_emit_select(struct radeon_cmdbuf *cmd, struct ac_pc_block *block,
                           uint32_t count, std::vector<uint32_t> *regs, uint32_t offset);
   void radeon_pc_sample_block(struct radeon_cmdbuf *cmd, struct ac_pc_block *block,
                               uint32_t count, uint64_t va);
   void radeon_pc_emit_block_instance_read(struct radeon_cmdbuf *cmd,
                                           struct ac_pc_block *block,
                                           uint32_t count, uint64_t va);
   void radeon_emit_inhibit_clockgating(struct radeon_cmdbuf *cmd, bool inhibit);
   void radeon_emit_spi_config_cntl(struct radeon_cmdbuf *cmd, bool enable);
   void radeon_emit_perfctr_shaders(struct radeon_cmdbuf *cmd, unsigned shaders);
   void radeon_emit_instance(struct radeon_cmdbuf *cmd, int se, int instance);
   void radeon_emit_windowed_counters(struct radeon_cmdbuf *cmd, bool enable);
   inline void radeon_emit(struct radeon_cmdbuf *cmd, uint32_t value);
   inline void radeon_set_uconfig_reg(struct radeon_cmdbuf*cmd , unsigned reg, unsigned value);
   inline void radeon_set_uconfig_reg_seq(struct radeon_cmdbuf*cmd , unsigned reg, unsigned num);
   inline void radeon_set_sh_reg(struct radeon_cmdbuf*cmd , unsigned reg, unsigned value);
   inline void radeon_set_sh_reg_seq(struct radeon_cmdbuf*cmd , unsigned reg, unsigned num);
   inline void radeon_set_perfctr_reg(struct radeon_cmdbuf*cmd , unsigned reg, unsigned value);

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
   void perfctr_submit(std::vector<uint32_t> *regs, struct pps_amdgpu_bo* perfctr_bo,
                       struct pps_amdgpu_bo *sample_bo, bool start, bool sample);
   void amdgpu_pc_set_offset(std::vector<uint32_t> *regs, std::vector<uint32_t> *reg_offset);
   void set_pstate(bool set_peak);
   uint64_t get_reg_num_simd();
   uint64_t get_reg_cus();
   inline bool is_gfx10();
};

inline void AMDPerf::radeon_emit(struct radeon_cmdbuf *cmd, uint32_t value)
{
   assert(cmd->cdw < cmd->reserved_dw);
   cmd->buf[cmd->cdw++] = value;
}

inline void AMDPerf::radeon_set_uconfig_reg(struct radeon_cmdbuf *cmd,
                                                   unsigned reg, unsigned value)
{
   radeon_set_uconfig_reg_seq(cmd, reg, 1);
   radeon_emit(cmd, value);
}

inline void AMDPerf::radeon_set_uconfig_reg_seq(struct radeon_cmdbuf *cmd,
                                                       unsigned reg, unsigned num)
{
   assert(reg >= CIK_UCONFIG_REG_OFFSET && reg < CIK_UCONFIG_REG_END);
   assert(cmd->cdw + 2 + num <= cmd->reserved_dw);
   assert(num);
   radeon_emit(cmd, PKT3(PKT3_SET_UCONFIG_REG, num, 0));
   radeon_emit(cmd, (reg - CIK_UCONFIG_REG_OFFSET) >> 2);
}

inline void AMDPerf::radeon_set_sh_reg(struct radeon_cmdbuf *cmd,
                                              unsigned reg, unsigned value)
{
   radeon_set_sh_reg_seq(cmd, reg, 1);
   radeon_emit(cmd ,value);
}

inline void AMDPerf::radeon_set_sh_reg_seq(struct radeon_cmdbuf *cmd,
                                                  unsigned reg, unsigned num)
{
   assert(reg >= SI_SH_REG_OFFSET && reg < SI_SH_REG_END);
   assert(cmd->cdw + 2 + num <= cmd->reserved_dw);
   assert(num);
   radeon_emit(cmd, PKT3(PKT3_SET_SH_REG, num, 0));
   radeon_emit(cmd, (reg - SI_SH_REG_OFFSET) >> 2);
}
inline void AMDPerf::radeon_set_perfctr_reg(struct radeon_cmdbuf *cmd,
                                                   unsigned reg, unsigned value)
{
   assert(reg >= CIK_UCONFIG_REG_OFFSET && reg < CIK_UCONFIG_REG_END);
   assert(cmd->cdw + 3 <= cmd->reserved_dw);
   bool filter_cam_workaround = info.gfx_level >= GFX10;
   radeon_emit(cmd, PKT3(PKT3_SET_UCONFIG_REG, 1, 0) | PKT3_RESET_FILTER_CAM_S(filter_cam_workaround));
   radeon_emit(cmd, (reg - CIK_UCONFIG_REG_OFFSET) >> 2);
   radeon_emit(cmd, value);
}

inline bool AMDPerf::is_gfx10()
{
   return info.gfx_level >= GFX10;
}
