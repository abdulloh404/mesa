/*
 * Copyright 2025 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "amd_pps_driver.h"

#include <dirent.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <strings.h>
#include <pps/pps.h>
#include <pps/pps_algorithm.h>
#include <xf86drm.h>
#include <sys/mman.h>
#include <inttypes.h>
#include <unistd.h>
#include <pthread.h>

#include "util/os_file.h"
#include "util/bitscan.h"
#include "util/u_math.h"
#include "util/u_memory.h"

#define PC_DESC(arg_op, arg_name, arg_desc, ...)                                       \
   (struct perfcounter_desc)                                                           \
   {                                                                                   \
      .op = arg_op, .regs = {__VA_ARGS__}, .name = arg_name, .description = arg_desc,  \
   }

#define ADD_PC(op, name, desc, ...)                                                    \
   descs.emplace_back(PC_DESC((op), name, desc, __VA_ARGS__));

namespace pps
{
uint64_t AMDDriver::get_min_sampling_period_ns()
{
   return 100000;
}

AMDDriver::AMDDriver()
{
}

AMDDriver::~AMDDriver()
{
}

bool AMDDriver::is_dump_perfcnt_preemptible() const
{
   return false;
}

void AMDDriver::enable_counter(uint32_t counter_id)
{
   auto &counter = counters[counter_id];
   enabled_counters.push_back(counter);
}

void AMDDriver::enable_all_counters()
{
   enabled_counters.reserve(counters.size());
   for (auto &counter : counters) {
      enabled_counters.push_back(counter);
   }
}

void AMDDriver::setup_counter()
{
   CounterGroup group  = {};
   group.name = "counters";
   groups.clear();
   counters.clear();
   perfCounters.clear();
   enabled_counters.clear();
   reg_offset.clear();
   regs.clear();
   descs.clear();
   groups.emplace_back(std::move(group));

   /* define perfcounters for GFX9/GFX10 refer to radv and amdvlk */
   auto* wave_ctr = perfcnt_create("Waves");
   ADD_PC(AMDGPU_PPS_PC_OP_SUM, wave_ctr->name, "Number of waves executed",
          SQ_PERF_SEL_WAVES);
   derivedCounter_create(wave_ctr->name, Counter::Units::None, [=]() {
      return *wave_ctr;
      }
   );

   if (!perf.is_gfx10()) {
      auto* salu_ctr = perfcnt_create("SALU Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, salu_ctr->name, "Number of SALU Instructions executed",
             SQ_PERF_SEL_INSTS_SALU_GFX9);
      derivedCounter_create(salu_ctr->name, Counter::Units::None, [=]() {
         return *salu_ctr;
         }
      );

      auto* SALU_ctr = perfcnt_create("SALU");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, SALU_ctr->name, "Number of cycles needed to execute",
             SQ_PERF_SEL_INST_CYCLES_SALU_GFX9);
      derivedCounter_create(SALU_ctr->name, Counter::Units::None, [=]() {
         return *SALU_ctr;
         }
      );

      auto* VALU_ctr = perfcnt_create("VALU");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, VALU_ctr->name, "Number of cycles working on a VALU instruction",
             SQ_PERF_SEL_ACTIVE_VALU_GFX9);
      derivedCounter_create(VALU_ctr->name, Counter::Units::None, [=]() {
         return *VALU_ctr;
         }
      );

      auto* BUSY_ctr = perfcnt_create("BUSY");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, BUSY_ctr->name, "CPF Busy",
             CPF_PERF_SEL_CPF_STAT_BUSY_GFX9);
      derivedCounter_create(BUSY_ctr->name, Counter::Units::None, [=]() {
         return *BUSY_ctr;
         }
      );

      auto* smem_ctr = perfcnt_create("SMEM Load Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, smem_ctr->name, "Number of SMEM instructions issued",
             SQ_PERF_SEL_INSTS_SMEM_GFX9);
      derivedCounter_create(smem_ctr->name, Counter::Units::None, [=]() {
         return *smem_ctr;
         }
      );

      auto* LDS_ctr = perfcnt_create("LDS Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, LDS_ctr->name, "Number of LDS instructions issued",
             SQ_PERF_SEL_INSTS_LDS_GFX9);
      derivedCounter_create(LDS_ctr->name, Counter::Units::None, [=]() {
         return *LDS_ctr;
         }
      );

      auto* GDS_ctr = perfcnt_create("GDS Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, GDS_ctr->name, "Number of GDS instructions issued",
             SQ_PERF_SEL_INSTS_GDS_GFX9);
      derivedCounter_create(GDS_ctr->name, Counter::Units::None, [=]() {
         return *GDS_ctr;
         }
      );

      auto* valu_ctr = perfcnt_create("VALU Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, valu_ctr->name, "Number of VALU instructions issued",
             SQ_PERF_SEL_INSTS_VALU_GFX9);
      derivedCounter_create(valu_ctr->name, Counter::Units::None, [=]() {
         return *valu_ctr;
         }
      );

      auto* L2_hit_ctr = perfcnt_create("L2 cache hit count");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, L2_hit_ctr->name, "Number of cache hits",
             TCC_PERF_SEL_HIT_GFX9);
      derivedCounter_create(L2_hit_ctr->name, Counter::Units::None, [=]() {
         return *L2_hit_ctr;
         }
      );

      auto* L2_miss_ctr = perfcnt_create("L2 cache miss count");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, L2_miss_ctr->name, "Number of cache misses",
             TCC_PERF_SEL_MISS_GFX9);
      derivedCounter_create(L2_miss_ctr->name, Counter::Units::None, [=]() {
         return *L2_miss_ctr;
         }
      );

      auto* L1_hit_ctr = perfcnt_create("L1 cache hit count");
      ADD_PC(AMDGPU_PPS_PC_OP_DELTA_WEIGHTED_4, L1_hit_ctr->name, "Hit count of L1 cache",
             TCP_PERF_SEL_TOTAL_CACHE_ACCESSES_GFX9, CONSTANT(1),
             TCP_PERF_SEL_TCC_READ_REQ_GFX9, CONSTANT(1),
             TCP_PERF_SEL_TCC_WRITE_REQ_GFX9, CONSTANT(1), CONSTANT(0), CONSTANT(0));
      derivedCounter_create(L1_hit_ctr->name, Counter::Units::None, [=]() {
         return *L1_hit_ctr;
         }
      );

      auto* L1_miss_ctr = perfcnt_create("L1 cache miss count");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM_WEIGHTED_4, L1_miss_ctr->name, "Miss count of L1 cache",
             TCP_PERF_SEL_TCC_READ_REQ_GFX9, CONSTANT(1),
             TCP_PERF_SEL_TCC_WRITE_REQ_GFX9, CONSTANT(1),
             CONSTANT(0), CONSTANT(0), CONSTANT(0), CONSTANT(0));
      derivedCounter_create(L1_miss_ctr->name, Counter::Units::None, [=]() {
         return *L1_miss_ctr;
         }
      );
   } else {
      auto* instructions_ctr = perfcnt_create("Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, instructions_ctr->name, "Number of Instructions executed",
             SQ_PERF_SEL_INSTS_ALL_EXEC_GFX10);
      derivedCounter_create(instructions_ctr->name, Counter::Units::None, [=]() {
         return *instructions_ctr;
         }
      );

      auto* valu_ctr = perfcnt_create("VALU Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, valu_ctr->name, "Number of VALU Instructions executed",
             SQ_PERF_SEL_INSTS_VALU_GFX10);
      derivedCounter_create(valu_ctr->name, Counter::Units::None, [=]() {
         return *valu_ctr;
         }
      );

      auto* salu_ctr = perfcnt_create("SALU Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, salu_ctr->name, "Number of SALU Instructions executed",
             SQ_PERF_SEL_INSTS_SALU_GFX10);
      derivedCounter_create(salu_ctr->name, Counter::Units::None, [=]() {
         return *salu_ctr;
         }
      );

      auto* vmem_load_ctr = perfcnt_create("VMEM Load Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, vmem_load_ctr->name, "Number of VMEM load instructions executed",
             SQ_PERF_SEL_INSTS_TEX_LOAD_GFX10);
      derivedCounter_create(vmem_load_ctr->name, Counter::Units::None, [=]() {
         return *vmem_load_ctr;
         }
      );

      auto* smem_ctr = perfcnt_create("SMEM Load Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, smem_ctr->name, "Number of SMEM load instructions executed",
             SQ_PERF_SEL_INSTS_SMEM_GFX10);
      derivedCounter_create(smem_ctr->name, Counter::Units::None, [=]() {
         return *smem_ctr;
         }
      );

      auto* vmem_store_ctr = perfcnt_create("VMEM Store Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, vmem_store_ctr->name, "Number of VMEM store instructions executed",
             SQ_PERF_SEL_INSTS_TEX_STORE_GFX10);
      derivedCounter_create(vmem_store_ctr->name, Counter::Units::None, [=]() {
         return *vmem_store_ctr;
         }
      );

      auto* LDS_ctr = perfcnt_create("LDS Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, LDS_ctr->name, "Number of LDS Instructions executed",
             SQ_PERF_SEL_INSTS_LDS_GFX10);
      derivedCounter_create(LDS_ctr->name, Counter::Units::None, [=]() {
         return *LDS_ctr;
         }
      );

      auto* GDS_ctr = perfcnt_create("GDS Instructions");
      ADD_PC(AMDGPU_PPS_PC_OP_SUM, GDS_ctr->name, "Number of GDS Instructions executed",
             SQ_PERF_SEL_INSTS_GDS_GFX10);
      derivedCounter_create(GDS_ctr->name, Counter::Units::None, [=]() {
         return *GDS_ctr;
         }
      );

      auto* valu_busy_ctr = perfcnt_create("VALU Busy");
      ADD_PC(AMDGPU_PPS_PC_OP_RATIO_DIVSCALE, valu_busy_ctr->name, "Percentage of time the VALU units are busy",
             SQ_PERF_SEL_INST_CYCLES_VALU_GFX10, CPF_PERF_SEL_CPF_STAT_BUSY_GFX10,
             CONSTANT(perf.get_reg_num_simd()));
      derivedCounter_create(valu_busy_ctr->name, Counter::Units::None, [=]() {
         return *valu_busy_ctr;
         }
      );

      auto* salu_busy_ctr = perfcnt_create("SALU Busy");
      ADD_PC(AMDGPU_PPS_PC_OP_RATIO_DIVSCALE, salu_busy_ctr->name, "Percentage of time the SALU units are busy",
             SQ_PERF_SEL_INSTS_SALU_GFX10, CPF_PERF_SEL_CPF_STAT_BUSY_GFX10,
             CONSTANT(perf.get_reg_cus()));
      derivedCounter_create(salu_busy_ctr->name, Counter::Units::None, [=]() {
         return *salu_busy_ctr;
         }
      );

      auto* L0_cache_ctr = perfcnt_create("L0 cache hit ratio");
      ADD_PC(AMDGPU_PPS_PC_OP_REVERSE_RATIO, L0_cache_ctr->name, "Hit ratio of L0 cache",
             TCP_PERF_SEL_REQ_MISS_GFX10, TCP_PERF_SEL_REQ_GFX10);
      derivedCounter_create(L0_cache_ctr->name, Counter::Units::None, [=]() {
         return *L0_cache_ctr;
         }
      );

      auto* L1_cache_ctr = perfcnt_create("L1 cache hit ratio");
      ADD_PC(AMDGPU_PPS_PC_OP_REVERSE_RATIO, L1_cache_ctr->name, "Hit ratio of L1 cache",
             GL1C_PERF_SEL_REQ_MISS, GL1C_PERF_SEL_REQ);
      derivedCounter_create(L1_cache_ctr->name, Counter::Units::None, [=]() {
         return *L1_cache_ctr;
         }
      );

      auto* L2_cache_ctr = perfcnt_create("L2 cache hit ratio");
      ADD_PC(AMDGPU_PPS_PC_OP_REVERSE_RATIO, L2_cache_ctr->name, "Hit ratio of L2 cache",
             GL2C_PERF_SEL_MISS_GFX10, GL2C_PERF_SEL_REQ);
      derivedCounter_create(L2_cache_ctr->name, Counter::Units::None, [=]() {
         return *L2_cache_ctr;
         }
      );
   }
}

bool AMDDriver::init_perfcnt()
{
   bool is_virtio = false;
   int ret;
   unsigned size = PERF_CTR_BO_PASS_OFFSET + sizeof(uint64_t) * PERF_CTR_MAX_PASSES;
   enum radeon_bo_flag flags = (enum radeon_bo_flag)(RADEON_FLAG_CPU_ACCESS |
                                                     RADEON_FLAG_NO_INTERPROCESS_SHARING |
                                                     RADEON_FLAG_GTT_WC);
   next_counter_id = 0;

   if (perf.is_dev_initialized())
      return true;

   if (drm_device.name == "virtio_gpu")
      is_virtio = true;
   if (!perf.amd_perf_init(drm_device.fd, is_virtio))
      return false;

   ret = perf.amdgpu_bo_create(4096, 4096, AMDGPU_GEM_DOMAIN_GTT,
                              flags, &sample_bo, PPS_BO_PRIORITY_UPLOAD_BUFFER);
   if (ret) {
      perf.amd_perf_destroy();
      return false;
   }

   ret = perf.amdgpu_bo_create(size, 4096, AMDGPU_GEM_DOMAIN_GTT,
                              flags, &perfctr_bo, PPS_BO_PRIORITY_UPLOAD_BUFFER);
   if (ret){
      perf.amdgpu_bo_destroy(sample_bo);
      perf.amd_perf_destroy();
      return false;
   }

   setup_counter();
   state.resize(next_counter_id);

   for (const auto &perfcnt : perfCounters)
      perfcnt.resolve();

   std::sort(regs.begin(), regs.end());
   regs.erase(std::unique(regs.begin(), regs.end()), regs.end());
   perf.amdgpu_pc_set_offset(&regs, &reg_offset);

   for (auto &desc : descs) {
      for (int i = 0; i < 8; i++) {
         if (!desc.regs[i]) {
            break;
         } else if (G_REG_CONSTANT(desc.regs[i])) {
            desc.reg_offset[i] = desc.regs[i];
         } else {
            int j = 0;
            for (auto reg : regs) {
               if (reg == desc.regs[i]) {
                  desc.reg_offset[i] = reg_offset[j];
                  break;
               }
               j++;
            }
         }
      }
   }

   perf.set_pstate(true);
   perf.perfctr_submit(&regs, perfctr_bo, sample_bo, true, true);

   return true;
}

void AMDDriver::enable_perfcnt(uint64_t sampling_period_ns)
{
}

void AMDDriver::disable_perfcnt()
{
   perf.set_pstate(false);
   perf.perfctr_submit(&regs, perfctr_bo, sample_bo, false, false);
   perf.amdgpu_bo_destroy(sample_bo);
   perf.amdgpu_bo_destroy(perfctr_bo);
   perf.amd_perf_destroy();
}

void AMDDriver::collect_perfcnt()
{
   last_dump_ts = perfetto::base::GetBootTimeNs().count();

   perf.perfctr_submit(&regs, perfctr_bo, sample_bo, false, true);
   for (const auto &perfcnt : perfCounters)
      perfcnt.collect();
}

bool AMDDriver::dump_perfcnt()
{
   auto last_ts = last_dump_ts;
   last_capture_ts = last_dump_ts;
   collect_perfcnt();
   auto elapsed_time_ns = last_dump_ts - last_ts;
   time = (float)elapsed_time_ns / 1000000000.0;
   return true;
}

uint64_t AMDDriver::next()
{
   auto ret = last_capture_ts;
   last_capture_ts = 0;
   return ret;
}

uint32_t AMDDriver::gpu_clock_id() const
{
   return perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME;
}

uint64_t AMDDriver::gpu_timestamp() const
{
   return perfetto::base::GetBootTimeNs().count();
}

bool AMDDriver::cpu_gpu_timestamp(uint64_t &cpu_timestamp,
                                  uint64_t &gpu_timestamp) const
{
   // not support
   return false;
}

/*
 * perfCounter
 */

AMDDriver::perfCounter*
AMDDriver::perfcnt_create(std::string name)
{
   auto* perfcnt = new perfCounter(this, name);
   perfCounters.emplace_back(*perfcnt);
   return perfcnt;
}

AMDDriver::perfCounter::perfCounter(AMDDriver *d, std::string name)
   : id {d->next_counter_id++}, d {d}, name {name}
{
}

double
AMDDriver::perfCounter::get_value() const
{
   return d->state[id].value;
}

void
AMDDriver::perfCounter::collect() const
{
   const uint64_t *data = (uint64_t *)d->sample_bo->cpu_map;
   uint64_t result = 0;
   switch(d->descs[id].op) {
   case AMDGPU_PPS_PC_OP_SUM:
      result = pc_sum_reg(d->descs[id].reg_offset[0], data);
      d->state[id].value = result;
      break;
   case AMDGPU_PPS_PC_OP_MAX:
      result = pc_max_reg(d->descs[id].reg_offset[0], data);
      d->state[id].value = result;
      break;
   case AMDGPU_PPS_PC_OP_SUM_WEIGHTED_4:
      for (uint32_t i = 0; i < 4; i++) {
         result += pc_sum_reg(d->descs[id].reg_offset[2 * i], data) *
                   pc_sum_reg(d->descs[id].reg_offset[2 * i + 1], data);
      }
      d->state[id].value = result;
      break;
   case AMDGPU_PPS_PC_OP_DELTA_WEIGHTED_4:
      result = pc_sum_reg(d->descs[id].reg_offset[0], data) *
               pc_sum_reg(d->descs[id].reg_offset[1], data);
      for (uint32_t i = 1; i < 4; i++) {
         result -= pc_sum_reg(d->descs[id].reg_offset[2 * i], data) *
                   pc_sum_reg(d->descs[id].reg_offset[2 * i + 1], data);
      }
      d->state[id].value = result;
      break;
   case AMDGPU_PPS_PC_OP_REVERSE_RATIO:
      result = (pc_sum_reg(d->descs[id].reg_offset[1], data) -
                pc_sum_reg(d->descs[id].reg_offset[0], data)) /
               (pc_sum_reg(d->descs[id].reg_offset[1], data) * 1.0) * 100.0;
      d->state[id].value = result;
      break;
   case AMDGPU_PPS_PC_OP_RATIO_DIVSCALE:
      result = pc_sum_reg(d->descs[id].reg_offset[0], data) /
               (pc_sum_reg(d->descs[id].reg_offset[1], data) * 1.0) /
               pc_sum_reg(d->descs[id].reg_offset[2], data) * 100.0;
      d->state[id].value = result;
      break;
   }
}

uint64_t
AMDDriver::perfCounter::pc_sum_reg(uint32_t reg_offset, const uint64_t *data) const
{
   uint32_t instances = G_REG_INSTANCES(reg_offset);
   uint32_t offset = G_REG_OFFSET(reg_offset) / 8;
   uint64_t result = 0;

   if (G_REG_CONSTANT(reg_offset))
      return reg_offset & 0x7fffffffu;

   for (unsigned i = 0; i < instances; ++i) {
      result += data[offset + 2 * i];
   }

   return result;
}

uint64_t
AMDDriver::perfCounter::pc_max_reg(uint32_t reg_offset, const uint64_t *data) const
{
   uint32_t instances = G_REG_INSTANCES(reg_offset);
   uint32_t offset = G_REG_OFFSET(reg_offset) / 8;
   uint64_t result = 0;

   if (G_REG_CONSTANT(reg_offset))
      return reg_offset & 0x7fffffffu;

   for (unsigned i = 0; i < instances; ++i) {
      result = MAX2(result, data[offset + 2 * i]);
   }

   return result;
}

void
AMDDriver::perfCounter::resolve() const
{
   d->state[id].value = 0;
   d->state[id].last_value = 0;
   for (unsigned i = 0; i < 8 && d->descs[id].regs[i]; i++) {
      if (!G_REG_CONSTANT(d->descs[id].regs[i]))
         d->regs.emplace_back(d->descs[id].regs[i]);
   }
   return;
}

/*
 * DerivedCounter
 */
AMDDriver::DerivedCounter::DerivedCounter(AMDDriver *d, std::string name,
					   Counter::Units units,
					   std::function<int64_t()> derive)
   : Counter(d->next_counter_id, name, 0)
{
   this->units = units;
   set_getter([=](const Counter &c, const Driver &d) {
      return derive();
      }
   );
}

AMDDriver::DerivedCounter
AMDDriver::derivedCounter_create(std::string name, Counter::Units units,
                                 std::function<int64_t()> derive)
{
   auto counter = DerivedCounter(this, name, units, derive);
   counters.emplace_back(counter);
   return counter;
}


} // namespace pps
