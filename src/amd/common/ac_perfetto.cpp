/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_perfetto.h"

#ifdef HAVE_PERFETTO

#include <stdio.h>
#include <unistd.h>

#if defined(__linux__)
#include <sys/syscall.h>
#endif

#include "util/macros.h"
#include "util/perf/u_perfetto.h"
#include "util/perf/u_perfetto_renderpass.h"
#include "util/u_process.h"

struct ACRenderpassTraits : public perfetto::DefaultDataSourceTraits {
   using IncrementalStateType = MesaRenderpassIncrementalState;
};

class ACRenderpassDataSource : public MesaRenderpassDataSource<ACRenderpassDataSource,
                                                               ACRenderpassTraits> {
};

PERFETTO_DECLARE_DATA_SOURCE_STATIC_MEMBERS(ACRenderpassDataSource);
PERFETTO_DEFINE_DATA_SOURCE_STATIC_MEMBERS(ACRenderpassDataSource);

static void
ac_ds_sync_timestamp(ACRenderpassDataSource::TraceContext &ctx,
                     struct ac_ds_device *device,
                     ac_ds_gpu_timestamp_ns_fn gpu_timestamp_ns)
{
   uint64_t cpu_ts = perfetto::base::GetBootTimeNs().count();

   if (cpu_ts < device->next_clock_sync_ns)
      return;

   uint64_t gpu_ts = gpu_timestamp_ns(device);
   uint32_t cpu_clock_id = perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME;

   device->sync_gpu_ts = gpu_ts;
   device->next_clock_sync_ns = cpu_ts + 1000000000ull;
   MesaRenderpassDataSource<ACRenderpassDataSource, ACRenderpassTraits>::
      EmitClockSync(ctx, cpu_ts, gpu_ts, cpu_clock_id, device->gpu_clock_id);
}

static void
ac_ds_send_descriptors(ACRenderpassDataSource::TraceContext &ctx,
                       struct ac_ds_device *device, int32_t pid,
                       const char *const *stage_names)
{
   PERFETTO_LOG("Sending renderstage descriptors");

   device->event_id = 0;
   list_for_each_entry(struct ac_ds_queue, queue, &device->queues, link) {
      for (uint32_t s = 0; s < queue->stage_count; s++)
         queue->stages[s].start_ns[0] = 0;
   }

   auto packet = ctx.NewTracePacket();
   packet->set_timestamp(perfetto::base::GetBootTimeNs().count());
   packet->set_timestamp_clock_id(perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME);
   packet->set_sequence_flags(
      perfetto::protos::pbzero::TracePacket::SEQ_INCREMENTAL_STATE_CLEARED);

   auto interned_data = packet->set_interned_data();
   {
      auto desc = interned_data->add_graphics_contexts();
      desc->set_iid(device->iid);
      desc->set_pid(pid);
      switch (device->api) {
      case AC_DS_API_OPENGL:
         desc->set_api(perfetto::protos::pbzero::InternedGraphicsContext_Api::OPEN_GL);
         break;
      case AC_DS_API_VULKAN:
         desc->set_api(perfetto::protos::pbzero::InternedGraphicsContext_Api::VULKAN);
         break;
      }
   }

   list_for_each_entry(struct ac_ds_queue, queue, &device->queues, link) {
      for (uint32_t s = 0; s < queue->stage_count; s++) {
         const char *stage_name = stage_names[s];
         char queue_name[100];
         snprintf(queue_name, sizeof(queue_name), "%.10s-%s-%u-%s",
                  util_get_process_name(), queue->name, s, stage_name);

         auto queue_desc = interned_data->add_gpu_specifications();
         queue_desc->set_iid(queue->stages[s].queue_iid);
         queue_desc->set_name(queue_name);

         auto stage_desc = interned_data->add_gpu_specifications();
         stage_desc->set_iid(queue->stages[s].stage_iid);
         stage_desc->set_name(stage_name);
      }
   }

   device->next_clock_sync_ns = 0;
}

typedef void (*trace_payload_as_extra_func)(perfetto::protos::pbzero::GpuRenderStageEvent *,
                                            const void *, const void *);

static void
ac_ds_emit_payload(perfetto::protos::pbzero::GpuRenderStageEvent *event,
                   const void *payload, void *payload_fn)
{
   if (!payload || !payload_fn)
      return;

   auto fn = reinterpret_cast<trace_payload_as_extra_func>(payload_fn);
   fn(event, payload, nullptr);
}

extern "C" void
ac_ds_end_stage(struct ac_ds_stage *stage, struct ac_ds_device *device,
                uint64_t ts_ns, uint64_t submission_id,
                const void *payload, void *payload_fn, int32_t pid,
                const char *const *stage_names,
                ac_ds_gpu_timestamp_ns_fn gpu_timestamp_ns)
{
   if (stage->level == 0)
      return;

   uint32_t level = --stage->level;
   if (level >= ARRAY_SIZE(stage->start_ns))
      return;

   uint64_t start_ns = stage->start_ns[level];
   if (!payload)
      payload = stage->payload[level];
   if (!payload_fn)
      payload_fn = stage->payload_fn[level];
   stage->start_ns[level] = 0;
   stage->payload[level] = NULL;
   stage->payload_fn[level] = NULL;

   if (!device->sync_gpu_ts || !start_ns || start_ns > ts_ns)
      return;

   uint64_t duration_ns = ts_ns - start_ns;
   uint64_t queue_iid = stage->queue_iid;
   uint64_t stage_iid = stage->stage_iid;

   ACRenderpassDataSource::Trace([=](ACRenderpassDataSource::TraceContext tctx) {
      if (auto state = tctx.GetIncrementalState(); state->was_cleared) {
         ac_ds_send_descriptors(tctx, device, pid, stage_names);
         state->was_cleared = false;
      }

      ac_ds_sync_timestamp(tctx, device, gpu_timestamp_ns);

      auto packet = tctx.NewTracePacket();
      packet->set_timestamp(start_ns);
      packet->set_timestamp_clock_id(device->gpu_clock_id);

      auto event = packet->set_gpu_render_stage_event();
      event->set_gpu_id(device->gpu_id);
      event->set_hw_queue_iid(queue_iid);
      event->set_stage_iid(stage_iid);
      event->set_context(device->iid);
      event->set_event_id(device->event_id++);
      event->set_duration(duration_ns);
      event->set_submission_id(submission_id);

      ac_ds_emit_payload(event, payload, payload_fn);
   });
}

extern "C" void
ac_ds_end_submit(struct ac_ds_queue *queue, uint64_t start_ts,
                 const char *const *stage_names,
                 ac_ds_gpu_timestamp_ns_fn gpu_timestamp_ns)
{
   struct ac_ds_device *device = queue->device;

   simple_mtx_lock(&device->perfetto_lock);

   if (!u_trace_should_process(device->trace_context)) {
      device->sync_gpu_ts = 0;
      device->next_clock_sync_ns = 0;
      simple_mtx_unlock(&device->perfetto_lock);
      return;
   }

   uint64_t end_ts = ac_ds_boot_time_ns();
   uint64_t duration_ns = end_ts - start_ts;
   uint64_t queue_id = (uintptr_t)queue;
   uint64_t submission_id = queue->submission_id++;
   int32_t pid = getpid();
#if defined(__linux__)
   int32_t tid = syscall(SYS_gettid);
#endif

   ACRenderpassDataSource::Trace([=](ACRenderpassDataSource::TraceContext tctx) {
      if (auto state = tctx.GetIncrementalState(); state->was_cleared) {
         ac_ds_send_descriptors(tctx, device, pid, stage_names);
         state->was_cleared = false;
      }

      ac_ds_sync_timestamp(tctx, device, gpu_timestamp_ns);

      auto packet = tctx.NewTracePacket();
      packet->set_timestamp(start_ts);

      auto event = packet->set_vulkan_api_event();
      auto submit = event->set_vk_queue_submit();
      submit->set_duration_ns(duration_ns);
      submit->set_vk_queue(queue_id);
      submit->set_submission_id(submission_id);
      submit->set_pid(pid);
#if defined(__linux__)
      submit->set_tid(tid);
#endif
   });
   simple_mtx_unlock(&device->perfetto_lock);
}

extern "C" void
ac_ds_register(const char *name)
{
   util_perfetto_init();

   perfetto::DataSourceDescriptor dsd;
   dsd.set_name(name);
   ACRenderpassDataSource::Register(dsd);
}

extern "C" uint64_t
ac_ds_boot_time_ns(void)
{
   return perfetto::base::GetBootTimeNs().count();
}

#endif /* HAVE_PERFETTO */
