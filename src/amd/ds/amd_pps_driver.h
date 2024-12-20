/*
 * Copyright 2025 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <pps/pps_driver.h>
#include "amd_pps_perf.h"
#include <vector>

namespace pps
{
class AMDDriver : public Driver
{
public:
   AMDDriver();
   ~AMDDriver();

   bool is_dump_perfcnt_preemptible() const override;
   uint64_t get_min_sampling_period_ns() override;
   bool init_perfcnt() override;
   void enable_counter(uint32_t counter_id) override;
   void enable_all_counters() override;
   void enable_perfcnt(uint64_t sampling_period_ns) override;
   void disable_perfcnt() override;
   bool dump_perfcnt() override;
   uint64_t next() override;
   uint32_t gpu_clock_id() const override;
   uint64_t gpu_timestamp() const override;
   bool cpu_gpu_timestamp(uint64_t &cpu_timestamp,
                          uint64_t &gpu_timestamp) const;

private:
   AMDPerf perf;
   struct pps_amdgpu_bo *sample_bo;
   struct pps_amdgpu_bo *perfctr_bo;
   uint64_t sampling_period_ns = 0;
   uint64_t last_gpu_timestamp = 0;
   uint64_t last_dump_ts = 0;
   uint64_t last_capture_ts;
   float time;
   uint32_t next_counter_id = 0;
   std::vector<unsigned> assigned_counters;

   // dump counter value
   void collect_perfcnt();
   void setup_counter();

   struct counterState {
      double last_value, value;
   };

   // save counter value
   std::vector<struct counterState> state;

   struct perfcounter_desc {
      enum amdgpu_pps_perfcounter_op op;
      uint32_t regs[8];
      uint32_t reg_offset[8];
      std::string name;
      char description[PPS_PERF_CTR_MAX_DESC_SIZE];
   };
   std::vector<struct perfcounter_desc> descs;
   std::vector<uint32_t>reg_offset;
   std::vector<uint32_t>regs;

   // performance counter of a GPU block
   class perfCounter {
   public:
      perfCounter(AMDDriver *d, std::string name);
      operator double() const { return get_value(); };
      void collect() const;
      void resolve() const;

      std::string name;

   private:
      double get_value() const;
      uint64_t pc_sum_reg(uint32_t reg_offset, const uint64_t *data) const;
      uint64_t pc_max_reg(uint32_t reg_offset, const uint64_t *data) const;

      uint32_t id;
      AMDDriver *d;
   };

   perfCounter* perfcnt_create(std::string name);

   std::vector<perfCounter> perfCounters;

   // derive pps Counter
   class DerivedCounter : public Counter {
   public:
      DerivedCounter(AMDDriver *d, std::string name, Counter::Units units,
                     std::function<int64_t()> derive);
   };

   DerivedCounter derivedCounter_create(std::string name, Counter::Units units,
                                        std::function<int64_t()> derive);
};
} //namespace pps
