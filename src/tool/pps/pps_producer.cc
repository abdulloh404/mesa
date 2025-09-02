/*
 * Copyright © 2019-2020 Collabora, Ltd.
 * Author: Antonio Caggiano <antonio.caggiano@collabora.com>
 * Author: Robert Beckett <bob.beckett@collabora.com>
 * Author: Corentin Noël <corentin.noel@collabora.com>
 *
 * SPDX-License-Identifier: MIT
 */

#include <cstdlib>
#include <cstring>
#include <thread>
#include <signal.h>
#include <atomic>

#include "util/detect_os.h"
#include "pps_datasource.h"
#include "pps_freq_monitor.h"

#define FREQ_MONITOR_FLAG "--freq-monitor"

static std::atomic<bool> g_shutdown_requested(false);
static std::thread g_freq_thread;

void signal_handler(int signum) {
   g_shutdown_requested.store(true);

   if (g_freq_thread.joinable()) {
      g_freq_thread.join();
   }

   exit(signum);
}

int init(std::string &driver_name)
{
   using namespace pps;

   // Connects to the system tracing service
   perfetto::TracingInitArgs args;
   args.backends = perfetto::kSystemBackend;
   perfetto::Tracing::Initialize(args);

   GpuDataSource::register_data_source(driver_name);

   const auto &driver = Driver::get_supported_drivers().at(driver_name);
   if (!driver->is_dump_perfcnt_preemptible())
      make_thread_rt();

   while (true) {
      GpuDataSource::wait_started();
      GpuDataSource::Trace(GpuDataSource::trace_callback);
   }

   return EXIT_SUCCESS;
}

int main(int argc, const char **argv)
{
   using namespace pps;
   
   signal(SIGINT, signal_handler);
   signal(SIGTERM, signal_handler);

   std::string driver_name;
   bool freq_monitor_enabled = false;

   for (int i = 1; i < argc; i++) {
      if (strcmp(argv[i], FREQ_MONITOR_FLAG) == 0) {
         freq_monitor_enabled = true;
      } else {
         driver_name = argv[i];
      }
   }

   if (freq_monitor_enabled) {
      g_freq_thread = std::thread([]() {
         FreqMonitor monitor;
         monitor.run_monitor(&g_shutdown_requested);
      });
   }

   if (driver_name.empty()) {
      driver_name = Driver::default_driver_name();
   } else {
      driver_name = Driver::find_driver_name(driver_name.c_str());
   }
   return init(driver_name);
}

#if DETECT_OS_ANDROID
extern "C" int start()
{
   using namespace pps;
   std::string driver_name = Driver::default_driver_name();
   return init(driver_name);
}
#endif
