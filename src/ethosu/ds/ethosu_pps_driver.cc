/*
 * Copyright © 2024 Raspberry Pi Ltd
 * SPDX-License-Identifier: MIT
 */

#include "ethosu_pps_driver.h"

#include <perfetto.h>
#include <string.h>
#include <string>

#include "perfcntrs/ethosu_perfcntrs.h"
#include "util/os_misc.h"
#include <xf86drm.h>

namespace pps
{

uint64_t
EthosUDriver::get_min_sampling_period_ns()
{
   return 100000;
}

bool
EthosUDriver::init_perfcnt()
{
   const char *ethosu_ds_counter_env = os_get_option("ETHOSU_DS_COUNTER");
   if (!ethosu_ds_counter_env || ethosu_ds_counter_env[0] == '\0')
      return false;

   perfcntrs = ethosu_perfcntrs_init(drm_device.fd);
   if (!perfcntrs)
      return false;

   groups.clear();
   counters.clear();
   enabled_counters.clear();

   struct drm_ethosu_perfmon_create createreq = { 0 };
   CounterGroup group = {};

   char *dup = strdup(ethosu_ds_counter_env);
   char *name = strtok(dup, ",");
   while (name != NULL && createreq.ncounters < DRM_ETHOSU_MAX_PERF_COUNTERS) {
      const struct ethosu_event *event = ethosu_perfcntrs_get_by_name(perfcntrs, name);
      if (event) {
         Counter counter_desc = {};

         counter_desc.units = Counter::Units::None;
         counter_desc.id = createreq.ncounters;
         counter_desc.name = event->name;
         counter_desc.group = group.id;
         counter_desc.getter = [this](
            const Counter &c, const Driver &dri) -> Counter::Value {
            return static_cast<int64_t>(values[c.id]);
         };

         counters.emplace_back(std::move(counter_desc));
         createreq.counters[createreq.ncounters++] = event->event_id;
      } else {
         PERFETTO_ELOG("Unkown performance counter name: %s", name);
      }

      name = strtok(NULL, ",");
   }

   free(dup);

   if (createreq.ncounters == 0)
      return false;

   int ret = drmIoctl(drm_device.fd, DRM_IOCTL_ETHOSU_PERFMON_CREATE, &createreq);
   if (ret != 0)
      PERFETTO_FATAL("Failed to create perfmon %s", strerror(errno));

   perfmon_id = createreq.id;

   return true;
}

void
EthosUDriver::enable_counter(uint32_t counter_id)
{
   enabled_counters.push_back(counters[counter_id]);
}

void
EthosUDriver::enable_all_counters()
{
   enabled_counters.reserve(counters.size());
   enabled_counters.insert(enabled_counters.end(), counters.begin(), counters.end());
}

void
EthosUDriver::enable_perfcnt(uint64_t sampling_period_ns)
{
   struct drm_ethosu_perfmon_set_global globalreq = {
      .id = perfmon_id,
   };

   int ret = drmIoctl(drm_device.fd, DRM_IOCTL_ETHOSU_PERFMON_SET_GLOBAL, &globalreq);
   if (ret != 0) {
      if (errno == ENOTTY)
         PERFETTO_FATAL("Failed to set global perfmon. Feature not available - update your kernel");
      else
         PERFETTO_FATAL("Failed to set global perfmon %s", strerror(errno));
   }
}

void
EthosUDriver::disable_perfcnt()
{
   struct drm_ethosu_perfmon_set_global globalreq = {
      .flags = DRM_ETHOSU_PERFMON_CLEAR_GLOBAL,
      .id = perfmon_id,
   };

   int ret = drmIoctl(drm_device.fd, DRM_IOCTL_ETHOSU_PERFMON_SET_GLOBAL, &globalreq);
   if (ret != 0)
      PERFETTO_FATAL("Failed to clear global perfmon %s", strerror(errno));

   struct drm_ethosu_perfmon_destroy destroyreq = {
      .id = perfmon_id,
   };

   ret = drmIoctl(drm_device.fd, DRM_IOCTL_ETHOSU_PERFMON_DESTROY, &destroyreq);
   if (ret != 0)
      PERFETTO_FATAL("Failed to destroy perfmon %s", strerror(errno));
}

bool
EthosUDriver::dump_perfcnt()
{
   last_dump_ts = perfetto::base::GetBootTimeNs().count();

   struct drm_ethosu_perfmon_get_values req = {
      .id = perfmon_id,
      .values_ptr = (uintptr_t)values,
   };

   int ret = drmIoctl(drm_device.fd, DRM_IOCTL_ETHOSU_PERFMON_GET_VALUES, &req);
   if (ret != 0) {
         PERFETTO_FATAL("Can't request perfmon counters values\n");
         return false;
   }

   return true;
}

uint64_t
EthosUDriver::next()
{
   auto ret = last_dump_ts;
   last_dump_ts = 0;
   return ret;
}

uint32_t
EthosUDriver::gpu_clock_id() const
{
   return perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME;
}

uint64_t
EthosUDriver::gpu_timestamp() const
{
   return perfetto::base::GetBootTimeNs().count();
}

bool
EthosUDriver::cpu_gpu_timestamp(uint64_t &, uint64_t &) const
{
   /* Not supported */
   return false;
}

} // namespace pps
