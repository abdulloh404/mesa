/*
 * Copyright 2026 Valve Corp.
 * SPDX-License-Identifier: MIT
 */
#include "nvk_perfetto.h"

#include <functional>
#ifndef ANDROID_LIBPERFETTO
#include <perfetto.h>
#else
#include <perfetto/tracing.h>
#endif

#include "c11/threads.h"
#include "util/log.h"
#include "util/macros.h"
#include "util/perf/u_perfetto.h"
#include "util/perf/u_perfetto_renderpass.h"
#include "util/timespec.h"
#include "util/u_process.h"

#include "nvk_tracepoints.h"
#include "nvk_tracepoints_perfetto.h"

struct NvkRenderpassTraits : public perfetto::DefaultDataSourceTraits {
   using IncrementalStateType = MesaRenderpassIncrementalState;
};
class NvkRenderpassDataSource
   : public MesaRenderpassDataSource<NvkRenderpassDataSource, NvkRenderpassTraits> {};

PERFETTO_DECLARE_DATA_SOURCE_STATIC_MEMBERS(NvkRenderpassDataSource);
PERFETTO_DEFINE_DATA_SOURCE_STATIC_MEMBERS(NvkRenderpassDataSource);

static const char *
get_stage_name(enum nvk_utrace_perfetto_stage stage)
{
   switch (stage) {
#define CASE(x) case NVK_UTRACE_PERFETTO_STAGE_##x: return #x
   CASE(CMDBUF); CASE(RENDER); CASE(DRAW); CASE(DISPATCH); CASE(CLEAR);
   CASE(COPY); CASE(BLIT); CASE(RESOLVE); CASE(STATE);
#undef CASE
   default: UNREACHABLE("bad stage");
   }
}

static void
emit_interned_data_packet(struct nvk_device *dev,
                          NvkRenderpassDataSource::TraceContext &ctx, uint64_t now)
{
   const struct nvk_utrace_perfetto *utp = nvk_utrace_perfetto_state(dev);
   auto packet = ctx.NewTracePacket();
   packet->set_timestamp(now);
   packet->set_sequence_flags(
      perfetto::protos::pbzero::TracePacket::SEQ_INCREMENTAL_STATE_CLEARED);
   auto interned = packet->set_interned_data();

   for (uint32_t i = 0; i < ARRAY_SIZE(utp->queue_iids); i++) {
      char name[64];
      snprintf(name, sizeof(name), "%s-queue-%u", util_get_process_name(), i);
      auto s = interned->add_gpu_specifications();
      s->set_iid(utp->queue_iids[i]);
      s->set_name(name);
   }
   for (uint32_t i = 0; i < ARRAY_SIZE(utp->stage_iids); i++) {
      auto s = interned->add_gpu_specifications();
      s->set_iid(utp->stage_iids[i]);
      s->set_name(get_stage_name((enum nvk_utrace_perfetto_stage)i));
   }
}

static void
emit_clock_snapshot_packet(struct nvk_device *dev,
                           NvkRenderpassDataSource::TraceContext &ctx)
{
   const struct nvk_utrace_perfetto *utp = nvk_utrace_perfetto_state(dev);
   const uint64_t gpu_ns = nvk_utrace_gpu_timestamp_ns(dev);
   const uint32_t cpu_clock_id = perfetto::protos::pbzero::BUILTIN_CLOCK_MONOTONIC_RAW;
   const uint64_t cpu_ns = perfetto::base::GetWallTimeRawNs().count();
   MesaRenderpassDataSource<NvkRenderpassDataSource, NvkRenderpassTraits>::
      EmitClockSync(ctx, cpu_ns, gpu_ns, cpu_clock_id, utp->gpu_clock_id);
}

static void
emit_setup_packets(struct nvk_device *dev,
                   NvkRenderpassDataSource::TraceContext &ctx)
{
   struct nvk_utrace_perfetto *utp = nvk_utrace_perfetto_state(dev);
   const uint64_t now = perfetto::base::GetBootTimeNs().count();
   auto state = ctx.GetIncrementalState();
   if (state->was_cleared) {
      emit_interned_data_packet(dev, ctx, now);
      state->was_cleared = false;
      utp->next_clock_snapshot = 0;
   }
   if (now >= utp->next_clock_snapshot) {
      emit_clock_snapshot_packet(dev, ctx);
      utp->next_clock_snapshot = now + NSEC_PER_SEC;
   }
}

static struct nvk_utrace_perfetto_event *
begin_event(struct nvk_device *dev, const struct nvk_utrace_flush_data *data,
            enum nvk_utrace_perfetto_stage stage)
{
   assert(data->queue_id < NVK_UTRACE_PERFETTO_QUEUE_COUNT);
   struct nvk_utrace_perfetto_queue *q =
      &nvk_utrace_perfetto_state(dev)->queues[data->queue_id];
   if (q->stack_depth >= NVK_UTRACE_PERFETTO_STACK_DEPTH) {
      q->stack_depth++;
      PERFETTO_ELOG("nvk: perfetto queue %u stack overflow", data->queue_id);
      return NULL;
   }
   struct nvk_utrace_perfetto_event *ev = &q->stack[q->stack_depth++];
   ev->stage = stage;
   return ev;
}

static struct nvk_utrace_perfetto_event *
end_event(struct nvk_device *dev, const struct nvk_utrace_flush_data *data,
          enum nvk_utrace_perfetto_stage stage)
{
   assert(data->queue_id < NVK_UTRACE_PERFETTO_QUEUE_COUNT);
   struct nvk_utrace_perfetto_queue *q =
      &nvk_utrace_perfetto_state(dev)->queues[data->queue_id];
   if (!q->stack_depth)
      return NULL;
   if (q->stack_depth > NVK_UTRACE_PERFETTO_STACK_DEPTH) {
      q->stack_depth--;
      return NULL;
   }
   struct nvk_utrace_perfetto_event *ev = &q->stack[--q->stack_depth];
   assert(ev->stage == stage);
   return ev;
}

static void
nvk_perfetto_begin(struct nvk_device *dev,
                   const struct nvk_utrace_flush_data *data,
                   enum nvk_utrace_perfetto_stage stage, uint64_t ts_ns,
                   const void *payload, size_t payload_size, void *replay)
{
   struct nvk_utrace_perfetto_event *ev = begin_event(dev, data, stage);
   if (!ev)
      return;
   struct nvk_utrace_perfetto *utp = nvk_utrace_perfetto_state(dev);
   if (utp->queues[data->queue_id].stack_depth == 1)
      utp->base_ts_ns = ts_ns;
   
   ev->begin_ns = ts_ns;
   ev->replay = replay;

   ev->payload = NULL;
   if (payload_size) {
      ev->payload = malloc(payload_size);
      if (ev->payload)
         memcpy(ev->payload, payload, payload_size);
      else
         PERFETTO_ELOG("nvk: failed to alloc perfetto begin payload");
   }
}

static void
nvk_perfetto_end(struct nvk_device *dev, const struct nvk_utrace_flush_data *data,
                 enum nvk_utrace_perfetto_stage stage, uint64_t ts_ns,
                 std::function<void(perfetto::protos::pbzero::GpuRenderStageEvent *)>
                    emit_extra)
{
   struct nvk_utrace_perfetto_event *ev = end_event(dev, data, stage);
   if (!ev)
      return;
   struct nvk_utrace_perfetto *utp = nvk_utrace_perfetto_state(dev);

   if (ev->begin_ns < utp->base_ts_ns || ev->begin_ns == 0 || ts_ns == 0 ||
       ts_ns <= ev->begin_ns) {
      free(ev->payload);
      ev->payload = NULL;
      return;
   }

   NvkRenderpassDataSource::Trace(
      [=](NvkRenderpassDataSource::TraceContext ctx) {
         struct nvk_utrace_perfetto *utp = nvk_utrace_perfetto_state(dev);
         emit_setup_packets(dev, ctx);

         auto packet = ctx.NewTracePacket();
         packet->set_timestamp(ev->begin_ns);
         packet->set_timestamp_clock_id(utp->gpu_clock_id);

         auto event = packet->set_gpu_render_stage_event();
         event->set_event_id(utp->event_id++);
         event->set_duration(ts_ns - ev->begin_ns);
         event->set_hw_queue_iid(utp->queue_iids[data->queue_id]);
         event->set_stage_iid(utp->stage_iids[stage]);
         event->set_context(utp->device_id);

         if (ev->replay && ev->payload)
            ((trace_payload_as_extra_func)ev->replay)(event, ev->payload, nullptr);

         emit_extra(event);
      });
      free(ev->payload);
      ev->payload = NULL;
}

#define NVK_PERFETTO_EVENT(tp, stage)                                          \
   void nvk_utrace_perfetto_begin_##tp(                                        \
      struct nvk_device *dev, uint64_t ts_ns, uint16_t tp_idx,                 \
      const void *flush_data, const struct trace_begin_##tp *payload,          \
      const void *indirect_data)                                               \
   {                                                                           \
      nvk_perfetto_begin(dev, (const struct nvk_utrace_flush_data *)flush_data,\
                         NVK_UTRACE_PERFETTO_STAGE_##stage, ts_ns, payload,    \
                         sizeof(*payload),                                     \
                         (void *)&trace_payload_as_extra_begin_##tp);          \
   }                                                                           \
   void nvk_utrace_perfetto_end_##tp(                                          \
      struct nvk_device *dev, uint64_t ts_ns, uint16_t tp_idx,                 \
      const void *flush_data, const struct trace_end_##tp *payload,            \
      const void *indirect_data)                                               \
   {                                                                           \
      auto extra = [=](perfetto::protos::pbzero::GpuRenderStageEvent *event) { \
         trace_payload_as_extra_end_##tp(event, payload, indirect_data);       \
      };                                                                       \
      nvk_perfetto_end(dev, (const struct nvk_utrace_flush_data *)flush_data,  \
                       NVK_UTRACE_PERFETTO_STAGE_##stage, ts_ns, extra);       \
   }

NVK_PERFETTO_EVENT(cmdbuf, CMDBUF)
NVK_PERFETTO_EVENT(render, RENDER)
NVK_PERFETTO_EVENT(draw, DRAW)
NVK_PERFETTO_EVENT(draw_indexed, DRAW)
NVK_PERFETTO_EVENT(draw_indirect, DRAW)
NVK_PERFETTO_EVENT(draw_indexed_indirect, DRAW)
NVK_PERFETTO_EVENT(dispatch, DISPATCH)
NVK_PERFETTO_EVENT(dispatch_indirect, DISPATCH)
NVK_PERFETTO_EVENT(clear_color_image, CLEAR)
NVK_PERFETTO_EVENT(clear_depth_stencil_image, CLEAR)
NVK_PERFETTO_EVENT(blit_image, BLIT)
NVK_PERFETTO_EVENT(resolve_image, RESOLVE)
NVK_PERFETTO_EVENT(copy_buffer_to_image, COPY)
NVK_PERFETTO_EVENT(copy_image_to_buffer, COPY)
NVK_PERFETTO_EVENT(copy_image, COPY)
NVK_PERFETTO_EVENT(fill_buffer, COPY)
NVK_PERFETTO_EVENT(copy_buffer, COPY)
NVK_PERFETTO_EVENT(update_buffer, COPY)
NVK_PERFETTO_EVENT(flush_gfx_state, STATE)
NVK_PERFETTO_EVENT(flush_descriptors, STATE)
NVK_PERFETTO_EVENT(flush_dynamic_state, STATE)
NVK_PERFETTO_EVENT(flush_gfx_shaders, STATE)
NVK_PERFETTO_EVENT(flush_gfx_cbufs, STATE)

static uint32_t get_gpu_clock_id(void)
{ 
   /* See: https://perfetto.dev/docs/concepts/clock-sync
    *
    * Use sequence-scoped clock (64 <= ID < 128) for GPU clock because
    * there's no central daemon emitting consistent snapshots for
    * synchronization between CPU and GPU clocks on behalf of renderstages
    * and counters producers.
    *
    * When CPU clock is the same with the authoritative trace clock
    * (normally default to CLOCK_BOOTTIME), perfetto drops the
    * non-monotonic snapshots to ensure validity of the global source clock
    * in the resolution graph. When they are different, the clocks are
    * marked invalid and the rest of the clock syncs will fail during trace
    * processing.
    *
    * Meanwhile, since the clock is now sequence-scoped (unique per
    * producer + writer pair within the tracing session), we can simply
    * pick 64.
    */
   return 64; 
}

static void
register_data_source(void)
{
   perfetto::DataSourceDescriptor dsd;
#if DETECT_OS_ANDROID
   dsd.set_name("gpu.renderstages");
#else
   dsd.set_name("gpu.renderstages.nouveau");
#endif
   NvkRenderpassDataSource::Register(dsd);
}

void
nvk_utrace_perfetto_init(struct nvk_device *dev, uint32_t queue_count)
{
   struct nvk_utrace_perfetto *utp = nvk_utrace_perfetto_state(dev);

   if (queue_count > NVK_UTRACE_PERFETTO_QUEUE_COUNT) {
      assert(!"NVK_UTRACE_PERFETTO_QUEUE_COUNT too small");
      return;
   }
   if (!nvk_utrace_gpu_timestamp_ns(dev))
      return;

   utp->gpu_clock_id = get_gpu_clock_id();
   utp->device_id = (uintptr_t)dev;

   uint64_t iid = 1;
   for (uint32_t i = 0; i < ARRAY_SIZE(utp->queue_iids); i++)
      utp->queue_iids[i] = iid++;
   for (uint32_t i = 0; i < ARRAY_SIZE(utp->stage_iids); i++)
      utp->stage_iids[i] = iid++;

   util_perfetto_set_default_clock(CLOCK_MONOTONIC_RAW);

   static once_flag once = ONCE_FLAG_INIT;
   call_once(&once, register_data_source);
}

void
nvk_utrace_perfetto_set_debug_utils_object_name(
   struct nvk_device *dev, const VkDebugUtilsObjectNameInfoEXT *pNameInfo)
{
   NvkRenderpassDataSource::Trace([=](NvkRenderpassDataSource::TraceContext tctx) {
      tctx.GetDataSourceLocked()->SetDebugUtilsObjectNameEXT(tctx, pNameInfo);
   });
}

void
nvk_utrace_perfetto_refresh_debug_utils_object_name(
   struct nvk_device *dev, const struct vk_object_base *object)
{
   NvkRenderpassDataSource::Trace([=](NvkRenderpassDataSource::TraceContext tctx) {
      tctx.GetDataSourceLocked()->RefreshSetDebugUtilsObjectNameEXT(tctx, object);
   });
}
