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

   auto* wave_ctr = perfcnt_create("Waves");
   derivedCounter_create("Waves", Counter::Units::None, [=]() {
      return *wave_ctr;
      }
   );
}

bool AMDDriver::init_perfcnt()
{
   bool is_virtio = false;
   next_counter_id = 0;

   if (perf.is_dev_initialized())
      return true;

   if (!perf.amd_perf_init(drm_device.fd, is_virtio))
      return false;

   setup_counter();
   state.resize(next_counter_id);

   for (const auto &perfcnt : perfCounters)
      perfcnt.resolve();

   return true;
}

void AMDDriver::enable_perfcnt(uint64_t sampling_period_ns)
{
}

void AMDDriver::disable_perfcnt()
{
   perf.amd_perf_destroy();
}

void AMDDriver::collect_perfcnt()
{
   last_dump_ts = perfetto::base::GetBootTimeNs().count();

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
