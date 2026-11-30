/*
 * Copyright © 2021 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "tu_perfetto.h"

#include "util/perf/u_perfetto.h"
#ifdef ANDROID_LIBPERFETTO
#include <perfetto/trace/gpu/vulkan_memory_event.pbzero.h>
#endif

#include "util/parson.h"
#include "util/perf/u_perfetto_renderpass.h"
#include "util/perf/u_trace.h"
#include "util/ralloc.h"
#include "util/u_process.h"

#include "tu_buffer.h"
#include "tu_cmd_buffer.h"
#include "tu_device.h"
#include "tu_image.h"
#include "tu_queue.h"
#include "tu_tracepoints.h"
#include "tu_tracepoints_perfetto.h"
#include "tu_trace_bin_layout.h"

/* we can't include tu_knl.h and tu_device.h */

int
tu_device_get_gpu_timestamp(struct tu_device *dev,
                            uint64_t *ts);
int
tu_device_get_suspend_count(struct tu_device *dev,
                            uint64_t *suspend_count);
uint64_t
tu_device_ticks_to_ns(struct tu_device *dev, uint64_t ts);

struct u_trace_context *
tu_device_get_u_trace(struct tu_device *device);

static const struct {
   const char *name;
   const char *desc;
} queues[] = {
   [ANNOTATIONS_QUEUE_ID] = {"Annotations", "Annotations Queue"},
   [BR_HW_QUEUE_ID] = {"GPU Queue 0", "Default Adreno Hardware Queue"},
   [BV_HW_QUEUE_ID] = {"GPU Queue 1", "Adreno Bin Visibility Queue"},
   [PERF_WARNINGS_QUEUE_ID] = {"Performance Warnings", "Performance Warnings Queue"},
};

static const struct {
   const char *name;
   const char *desc;
} stages[] = {
   [CMD_BUFFER_STAGE_ID]     = { "Command Buffer" },
   [CMD_BUFFER_ANNOTATION_STAGE_ID]     = { "Annotation", "Command Buffer Annotation" },
   [RENDER_PASS_STAGE_ID]    = { "Render Pass" },
   [SECONDARY_CMD_BUFFER_STAGE_ID] = { "Secondary Command Buffer" },
   [CMD_BUFFER_ANNOTATION_RENDER_PASS_STAGE_ID]    = { "Annotation", "Render Pass Command Buffer Annotation" },
   [BINNING_STAGE_ID]        = { "Binning", "Perform Visibility pass and determine target bins" },
   [CONCURRENT_BINNING_STAGE_ID] = { "Concurrent Binning", "Perform concurrent Visibility pass and determine target bins" },
   [CONCURRENT_BINNING_BARRIER_STAGE_ID] = {"Concurrent Binning Barrier", "Concurrent binning cannot happen earlier than this point"},
   [GMEM_STAGE_ID]           = { "GMEM", "Rendering to GMEM" },
   [BYPASS_STAGE_ID]         = { "Bypass", "Rendering to system memory" },
   [BLIT_STAGE_ID]           = { "Blit", "Performing a Blit operation" },
   [DRAW_STAGE_ID]           = { "Draw", "Performing a graphics-pipeline draw" },
   [COMPUTE_STAGE_ID]        = { "Compute", "Compute job" },
   [CLEAR_SYSMEM_STAGE_ID]   = { "Clear Sysmem", "" },
   [CLEAR_GMEM_STAGE_ID]     = { "Clear GMEM", "Per-tile (GMEM) clear" },
   [GENERIC_CLEAR_STAGE_ID]  = { "Clear Sysmem/Gmem", ""},
   [GMEM_LOAD_STAGE_ID]      = { "GMEM Load", "Per tile system memory to GMEM load" },
   [GMEM_STORE_STAGE_ID]     = { "GMEM Store", "Per tile GMEM to system memory store" },
   [SYSMEM_RESOLVE_STAGE_ID] = { "SysMem Resolve", "System memory MSAA resolve" },
   [CUSTOM_RESOLVE_STAGE_ID] = { "Custom Resolve", "Custom resolve via shader" },
   [CLEAR_COLOR_IMAGE_STAGE_ID] = { "Clear Color Image", "" },
   [CLEAR_DEPTH_STENCIL_IMAGE_STAGE_ID] = { "Clear Depth Stencil Image", "" },
   [COPY_BUFFER_TO_IMAGE_STAGE_ID] = { "Copy Buffer to Image", "" },
   [COPY_IMAGE_TO_BUFFER_STAGE_ID] = { "Copy Image to Buffer", "" },
   [COPY_IMAGE_STAGE_ID] = { "Copy Image", "" },
   [RESOLVE_IMAGE_STAGE_ID] = { "Resolve Image", "" },
   [FILL_BUFFER_STAGE_ID] = { "Fill Buffer", "" },
   [COPY_BUFFER_STAGE_ID] = { "Copy Buffer", "" },
   [UPDATE_BUFFER_STAGE_ID] = { "Update Buffer", "" },
   [SLOW_CLEAR_LRZ_STAGE_ID] = { "Slow Clear LRZ", "Perform slow clear of LRZ for this image, should be avoided" },
   [DISABLE_LRZ_STAGE_ID] = { "Disable LRZ", "Disable LRZ for this image, should be avoided" },
   [WARNING_SLOW_CLEAR_LRZ_STAGE_ID] = {
      "Slow LRZ Clear",
     "LRZ fast clear is not used. Possible causes:\n"
     "- The depth image is too large (width x height x layers x msaa) for LRZ fast clear\n"
     "- [Adreno A6XX] LRZ is being cleared with a depth clear value other than 0.0 or 1.0"
    },
   [WARNING_DEPTH_IMAGE_NO_LRZ_STAGE_ID] = {
     "Depth Image Without LRZ",
     "LRZ isn't used because the depth image width x height x layers x msaa is too large"
    },
   [WARNING_LRZ_DISABLED_STAGE_ID] = {
      "LRZ Read/Write Disabled",
     "LRZ read/write is disabled for the rest of the RP. This should be avoided near the start of the RP, but is OK near the end" },
   [WARNING_LRZ_WRITE_DISABLED_STAGE_ID] = {
      "LRZ Write Disabled",
     "LRZ write is disabled for the rest of the RP. Avoid this near the start of the RP, it is OK near the end" },
   [WARNING_FDM_FORCE_DISABLED_STAGE_ID] = {
      "FDM Force Disabled",
     "FDM is disabled due to the presence of LOAD_OP_LOAD or LOAD_OP_STORE" },
};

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
static constexpr uint32_t gpu_clock_id = 64;

static uint64_t
get_iid()
{
   static uint64_t iid = 1;
   return p_atomic_inc_return(&iid);
}

struct TuRenderpassTraits : public perfetto::DefaultDataSourceTraits {
   using IncrementalStateType = MesaRenderpassIncrementalState;
};

class TuRenderpassDataSource : public MesaRenderpassDataSource<TuRenderpassDataSource,
                                                               TuRenderpassTraits> {
};

PERFETTO_DECLARE_DATA_SOURCE_STATIC_MEMBERS(TuRenderpassDataSource);
PERFETTO_DEFINE_DATA_SOURCE_STATIC_MEMBERS(TuRenderpassDataSource);

static void
setup_incremental_state(TuRenderpassDataSource::TraceContext &ctx,
                        struct tu_device *dev)
{
   auto state = ctx.GetIncrementalState();
   if (!state->was_cleared)
      return;

   state->was_cleared = false;

   PERFETTO_LOG("Sending renderstage descriptors");

   auto packet = ctx.NewTracePacket();

   packet->set_timestamp(perfetto::base::GetBootTimeNs().count());
   packet->set_timestamp_clock_id(perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME);
   /* This must be set before interned data is sent. */
   packet->set_sequence_flags(perfetto::protos::pbzero::TracePacket::SEQ_INCREMENTAL_STATE_CLEARED);

   auto interned_data = packet->set_interned_data();

   {
      auto desc = interned_data->add_graphics_contexts();
      desc->set_iid(dev->perfetto.context_iid);
      desc->set_pid(getpid());
      desc->set_api(perfetto::protos::pbzero::InternedGraphicsContext_Api::VULKAN);
   }

   for (unsigned i = 0; i < ARRAY_SIZE(queues); i++) {
      char name[100];
      auto desc = interned_data->add_gpu_specifications();

      snprintf(name, sizeof(name), "%.10s-%02u-%s",
               util_get_process_name(), i, queues[i].name);
      desc->set_iid(dev->perfetto.queue_iids[i]);
      desc->set_name(name);
      desc->set_description(queues[i].desc);
   }

   for (unsigned i = 0; i < ARRAY_SIZE(stages); i++) {
      auto desc = interned_data->add_gpu_specifications();

      desc->set_iid(dev->perfetto.stage_iids[i]);
      desc->set_name(stages[i].name);
      if (stages[i].desc)
         desc->set_description(stages[i].desc);
   }
}

struct TuCounterState {
   struct CounterSpec {
      enum class Type {
         ID,
         Name,
      } type;

      uint32_t id;
      std::string name;
   };

   struct {
      simple_mtx_t mtx = SIMPLE_MTX_INITIALIZER;
      uint32_t id { 0 };
      std::vector<CounterSpec> counter_specs;
   } configuration;

   struct {
      simple_mtx_t mtx = SIMPLE_MTX_INITIALIZER;
      struct list_head list = { &list, &list };
   } gpu_counter_states;

   static uint64_t GetPerfcntrCounterValue(const size_t *perfcntr_map, const uint64_t *perfcntr_values)
   {
      return perfcntr_values[perfcntr_map[0]];
   }

   static struct tu_perfetto_counter_state CreateCounterStateForID(struct tu_perfetto_gpu_counter_state *gcs, uint32_t id)
   {
      struct tu_perfetto_counter_state counter_state = { .type = tu_perfetto_counter_type_invalid };

      uint32_t group_id = id / 1000;
      uint32_t countable_id = id % 1000;

      if (group_id >= gcs->perfcntr.num_groups)
         return counter_state;
      const struct fd_perfcntr_group *group = &gcs->perfcntr.groups[group_id];

      if (countable_id >= group->num_countables)
         return counter_state;
      const struct fd_perfcntr_countable *countable = &group->countables[countable_id];

      counter_state.type = tu_perfetto_counter_type_perfcntr;
      counter_state.counter_id = id;
      counter_state.perfcntr = { .group = group, .countable = countable };
      return counter_state;
   }

   static struct tu_perfetto_counter_state CreateCounterStateForName(struct tu_perfetto_gpu_counter_state *gcs, const std::string& name)
   {
      struct tu_perfetto_counter_state counter_state = { .type = tu_perfetto_counter_type_invalid };

      auto dot_pos = name.find('.');
      if (dot_pos == std::string_view::npos || !dot_pos || dot_pos >= (name.size() - 1)) {
         PERFETTO_ELOG("Invalid counter name '%.*s'", int(name.size()), name.data());
         return counter_state;
      }

      auto group_name = name.substr(0, dot_pos);
      auto countable_name = name.substr(dot_pos + 1);

      const struct fd_perfcntr_group *group = NULL;
      uint32_t group_id = 0;
      for (; group_id < gcs->perfcntr.num_groups; ++group_id) {
         if (!strcmp(gcs->perfcntr.groups[group_id].name, group_name.c_str())) {
            group = &gcs->perfcntr.groups[group_id];
            break;
         }
      }
      if (!group)
         return counter_state;

      const struct fd_perfcntr_countable *countable = NULL;
      uint32_t countable_id = 0;
      for (; countable_id < group->num_countables; ++countable_id) {
         if (!strcmp(group->countables[countable_id].name, countable_name.c_str())) {
            countable = &group->countables[countable_id];
            break;
         }
      }
      if (!countable)
         return counter_state;

      counter_state.type = tu_perfetto_counter_type_perfcntr;
      counter_state.counter_id = group_id * 1000 + countable_id;
      counter_state.perfcntr = { .group = group, .countable = countable };
      return counter_state;
   }

   static void AddPerfcntrCounter(struct tu_perfetto_gpu_counter_state *gcs, struct tu_perfetto_counter_state *counter_state, struct util_dynarray *perfcntrs)
   {
      const struct fd_perfcntr_counter *counter = fd_perfcntr_reserve(gcs->perfcntr.state,
                                                                      counter_state->perfcntr.group,
                                                                      counter_state->perfcntr.countable);
      if (!counter) {
         PERFETTO_ELOG("Unable to reserve perfcntrs for %s::%s",
            counter_state->perfcntr.group->name,
            counter_state->perfcntr.countable->name);
         counter_state->type = tu_perfetto_counter_type_invalid;
         return;
      }

      size_t perfcntr_index = 0;
      util_dynarray_foreach(perfcntrs, struct tu_perfetto_perfcntr_state, perfcntr_state) {
         if (counter == perfcntr_state->counter)
            break;
         ++perfcntr_index;
      }

      if (perfcntr_index == util_dynarray_num_elements(perfcntrs, struct tu_perfetto_perfcntr_state)) {
         struct tu_perfetto_perfcntr_state perfcntr_state = {
            .counter = counter,
         };
         util_dynarray_append(perfcntrs, perfcntr_state);
      } else {
         fd_perfcntr_release(gcs->perfcntr.state, counter);
      }

      counter_state->num_perfcntrs = 1;
      counter_state->perfcntr_map[0] = perfcntr_index;
      counter_state->get_value = GetPerfcntrCounterValue;
   }

   void ApplyCounterState(struct tu_perfetto_gpu_counter_state *gcs)
   {
      simple_mtx_lock(&gcs->mtx);
      simple_mtx_lock(&configuration.mtx);
      if (gcs->configuration_id == configuration.id) {
         simple_mtx_unlock(&configuration.mtx);
         simple_mtx_unlock(&gcs->mtx);
         return;
      }

      gcs->configuration_id = configuration.id;

      struct Counter {
         CounterSpec spec;
         struct tu_perfetto_counter_state state;
      };
      std::vector<Counter> counters;
      for (auto &counter_spec : configuration.counter_specs) {
         struct tu_perfetto_counter_state counter_state { .type = tu_perfetto_counter_type_invalid };
         switch (counter_spec.type) {
         case CounterSpec::Type::ID:
            counter_state = CreateCounterStateForID(gcs, counter_spec.id);
            if (counter_state.type == tu_perfetto_counter_type_invalid)
               PERFETTO_ELOG("Counter ID %u: unable to create counter state", counter_spec.id);
            break;
         case CounterSpec::Type::Name:
            counter_state = CreateCounterStateForName(gcs, counter_spec.name);
            if (counter_state.type == tu_perfetto_counter_type_invalid)
               PERFETTO_ELOG("Counter name %s: unable to create counter state", counter_spec.name.c_str());
            break;
         }

         if (counter_state.type == tu_perfetto_counter_type_invalid)
            continue;

         auto it = std::find_if(counters.begin(), counters.end(),
                                [&](auto& counter) { return counter.state.counter_id == counter_state.counter_id; });
         if (it == counters.end())
            counters.push_back({ counter_spec, counter_state });
      }

      simple_mtx_unlock(&configuration.mtx);

      util_dynarray_fini(&gcs->counters);
      util_dynarray_foreach(&gcs->perfcntrs, struct tu_perfetto_perfcntr_state, perfcntr_state)
         fd_perfcntr_release(gcs->perfcntr.state, perfcntr_state->counter);
      util_dynarray_fini(&gcs->perfcntrs);

      for (auto &counter : counters) {
         switch (counter.state.type) {
         case tu_perfetto_counter_type_invalid:
            continue;
         case tu_perfetto_counter_type_perfcntr:
            AddPerfcntrCounter(gcs, &counter.state, &gcs->perfcntrs);
            break;
         case tu_perfetto_counter_type_derived:
            PERFETTO_LOG("Derived counter type: not yet supported");
            continue;
         }

         if (counter.state.type == tu_perfetto_counter_type_invalid) {
            switch (counter.spec.type) {
            case CounterSpec::Type::ID:
               PERFETTO_ELOG("Counter ID %u: unable to reserve necessary perfcntrs", counter.spec.id);
               break;
            case CounterSpec::Type::Name:
               PERFETTO_ELOG("Counter name %s: unable to reserve necessary perfcntrs", counter.spec.name.c_str());
               break;
            }
            continue;
         }

         if (1) {
            PERFETTO_LOG("Enabled counter ID %u (configured as ID %u, name '%s'):",
               counter.state.counter_id, counter.spec.id, counter.spec.name.c_str());
            if (counter.state.type == tu_perfetto_counter_type_perfcntr)
               PERFETTO_LOG("  perfcntr type, perfcntr_map[0] = %zu", counter.state.perfcntr_map[0]);
         }

         util_dynarray_append(&gcs->counters, counter.state);
      }

      size_t num_perfcntrs = util_dynarray_num_elements(&gcs->perfcntrs, struct tu_perfetto_perfcntr_state);
      gcs->samples = reinterpret_cast<uint64_t *>(
         reralloc_array_size(gcs->mem_ctx, gcs->samples, sizeof(uint64_t), num_perfcntrs));
      memset(gcs->samples, 0, sizeof(uint64_t) * num_perfcntrs);

      simple_mtx_unlock(&gcs->mtx);
   }
};

static TuCounterState tu_counter_state;

void
tu_perfetto_init_state(struct tu_device *dev)
{
   struct tu_perfetto_state *state = &dev->perfetto;

   mtx_init(&state->pending_clocks_sync_mtx, mtx_plain);

   state->context_iid = get_iid();
   state->event_id = 0;
   for (unsigned i = 0; i < ARRAY_SIZE(state->queue_iids); i++)
      state->queue_iids[i] = get_iid();
   for (unsigned i = 0; i < ARRAY_SIZE(state->stage_iids); i++)
      state->stage_iids[i] = get_iid();

   list_inithead(&state->gpu_counter_state.link);

   state->gpu_counter_state.mem_ctx = ralloc_context(NULL);
   simple_mtx_init(&state->gpu_counter_state.mtx, mtx_plain);
   state->gpu_counter_state.configuration_id = 0;
   util_dynarray_init(&state->gpu_counter_state.counters, state->gpu_counter_state.mem_ctx);
   util_dynarray_init(&state->gpu_counter_state.perfcntrs, state->gpu_counter_state.mem_ctx);
}

void
tu_perfetto_init_gpu_counter_state(struct tu_device *dev)
{
   struct tu_perfetto_state *state = &dev->perfetto;

   state->gpu_counter_state.perfcntr.state = dev->perfcntrs;
   state->gpu_counter_state.perfcntr.groups = fd_perfcntrs(&dev->physical_device->dev_id, &state->gpu_counter_state.perfcntr.num_groups);

   simple_mtx_lock(&tu_counter_state.gpu_counter_states.mtx);
   list_addtail(&state->gpu_counter_state.link, &tu_counter_state.gpu_counter_states.list);
   tu_counter_state.ApplyCounterState(&state->gpu_counter_state);
   simple_mtx_unlock(&tu_counter_state.gpu_counter_states.mtx);
}

void
tu_perfetto_destroy_state(struct tu_device *dev)
{
   struct tu_perfetto_state *state = &dev->perfetto;

   mtx_destroy(&state->pending_clocks_sync_mtx);

   simple_mtx_lock(&tu_counter_state.gpu_counter_states.mtx);
   list_delinit(&state->gpu_counter_state.link);
   simple_mtx_unlock(&tu_counter_state.gpu_counter_states.mtx);

   util_dynarray_fini(&state->gpu_counter_state.counters);
   util_dynarray_foreach(&state->gpu_counter_state.perfcntrs, struct tu_perfetto_perfcntr_state, counter_state)
      fd_perfcntr_release(state->gpu_counter_state.perfcntr.state, counter_state->counter);
   util_dynarray_fini(&state->gpu_counter_state.perfcntrs);
   simple_mtx_destroy(&state->gpu_counter_state.mtx);
   ralloc_free(state->gpu_counter_state.mem_ctx);
}

static void
stage_cleanup(struct tu_perfetto_stage *stage)
{
   free(const_cast<void *>(stage->payload));

   stage->payload = nullptr;
   stage->start_payload_function = nullptr;
}

static struct tu_perfetto_stage *
stage_push(struct tu_perfetto_stage_stack *stack)
{
   if (stack->stage_depth >= ARRAY_SIZE(stack->stages)) {
      stack->skipped_depth++;
      return NULL;
   }

   return &stack->stages[stack->stage_depth++];
}

static struct tu_perfetto_stage *
stage_pop(struct tu_perfetto_stage_stack *stack)
{
   if (!stack->stage_depth)
      return NULL;

   if (stack->skipped_depth) {
      stack->skipped_depth--;
      return NULL;
   }

   return &stack->stages[--stack->stage_depth];
}

static struct tu_perfetto_stage_stack *
get_stack(struct tu_device *dev, enum tu_stage_id stage_id)
{
   switch (stage_id) {
   case CMD_BUFFER_ANNOTATION_STAGE_ID:
   case CMD_BUFFER_ANNOTATION_RENDER_PASS_STAGE_ID:
      return &dev->perfetto.annotations_stack;
   case WARNING_SLOW_CLEAR_LRZ_STAGE_ID:
   case WARNING_DEPTH_IMAGE_NO_LRZ_STAGE_ID:
   case WARNING_LRZ_DISABLED_STAGE_ID:
   case WARNING_LRZ_WRITE_DISABLED_STAGE_ID:
   case WARNING_FDM_FORCE_DISABLED_STAGE_ID:
      return &dev->perfetto.sticky_warnings_stack;
   default:
      return &dev->perfetto.render_stack;
   }
}

static void
stage_start(struct tu_device *dev,
            uint64_t ts_ns,
            enum tu_stage_id stage_id,
            const void *payload = nullptr,
            size_t payload_size = 0,
            const void *indirect = nullptr,
            trace_payload_as_extra_func payload_as_extra = nullptr)
{
   struct tu_perfetto_stage_stack *stack = get_stack(dev, stage_id);
   struct tu_perfetto_stage *stage = stage_push(stack);

   if (!stage) {
      PERFETTO_ELOG("stage %d is nested too deep", stage_id);
      return;
   }

   if (payload) {
      void* new_payload = malloc(payload_size);
      if (new_payload)
         memcpy(new_payload, payload, payload_size);
      else
         PERFETTO_ELOG("Failed to allocate payload for stage %d", stage_id);
      payload = new_payload;
   }

   *stage = (struct tu_perfetto_stage) {
      .stage_id = stage_id,
      .start_ts = ts_ns,
      .payload = payload,
      .start_payload_function = reinterpret_cast<void *>(payload_as_extra),
   };
}

static void
stage_end(struct tu_device *dev, uint64_t ts_ns, enum tu_stage_id stage_id,
          const char *app_event,
          const void *flush_data,
          const void* payload = nullptr,
          const void *indirect = nullptr,
          trace_payload_as_extra_func payload_as_extra = nullptr)
{
   struct tu_perfetto_state *state = &dev->perfetto;
   struct tu_perfetto_stage_stack *stack = get_stack(dev, stage_id);
   struct tu_perfetto_stage *stage = stage_pop(stack);
   auto trace_flush_data =
      static_cast<const struct tu_u_trace_submission_data *>(flush_data);
   uint32_t submission_id = trace_flush_data->submission_id;
   uint64_t gpu_ts_offset = trace_flush_data->gpu_ts_offset;

   if (!stage)
      return;

   uint64_t duration = ts_ns - stage->start_ts;
   /* Zero duration can only happen when tracepoints did not happen on GPU. */
   if (duration == 0) {
      stage_cleanup(stage);
      return;
   }

   if (stage->stage_id != stage_id) {
      PERFETTO_ELOG("stage %d ended while stage %d is expected",
            stage_id, stage->stage_id);
      stage_cleanup(stage);
      return;
   }

   /* We use sequence-scoped clock for GPU time with perfetto.
    * Different threads have different scopes, so we have to sync clocks
    * in the same thread where renderstage events are emitted.
    */
   if (state->has_pending_clocks_sync) {
      mtx_lock(&state->pending_clocks_sync_mtx);
      struct tu_perfetto_clocks clocks = state->pending_clocks_sync;
      state->has_pending_clocks_sync = false;
      mtx_unlock(&state->pending_clocks_sync_mtx);

      tu_perfetto_emit_clock_sync(&clocks);
   }

   uint32_t queue_id = BR_HW_QUEUE_ID;

   /* Warnings should last until the end of the corresponding stage.
    * This is a roundabout way to achive that, since we don't track
    * which stage warning corresponds to.
    */
   if (stage_id != CLEAR_SYSMEM_STAGE_ID &&
       stage_id != CLEAR_GMEM_STAGE_ID &&
       stage_id != GENERIC_CLEAR_STAGE_ID &&
       stage_id != GMEM_LOAD_STAGE_ID &&
       stage_id != GMEM_STORE_STAGE_ID) {
      while (dev->perfetto.sticky_warnings_stack.stage_depth > 0) {
         struct tu_perfetto_stage *stage =
            &dev->perfetto.sticky_warnings_stack.stages[dev->perfetto.sticky_warnings_stack.stage_depth - 1];
         stage_end(dev, ts_ns, static_cast<tu_stage_id>(stage->stage_id), nullptr, flush_data);
      }
   }

   switch (stage->stage_id) {
      case CMD_BUFFER_ANNOTATION_STAGE_ID:
      case CMD_BUFFER_ANNOTATION_RENDER_PASS_STAGE_ID:
         queue_id = ANNOTATIONS_QUEUE_ID;
         break;
      /* We only know dynamically whether concurrent binning was enabled. Just
       * assume it is and always make binning appear on the BV timeline.
       */
      case CONCURRENT_BINNING_STAGE_ID:
      case CONCURRENT_BINNING_BARRIER_STAGE_ID:
         queue_id = BV_HW_QUEUE_ID;
         break;
      case WARNING_SLOW_CLEAR_LRZ_STAGE_ID:
      case WARNING_DEPTH_IMAGE_NO_LRZ_STAGE_ID:
      case WARNING_LRZ_DISABLED_STAGE_ID:
      case WARNING_LRZ_WRITE_DISABLED_STAGE_ID:
      case WARNING_FDM_FORCE_DISABLED_STAGE_ID:
         queue_id = PERF_WARNINGS_QUEUE_ID;
         break;
      default:
         break;
   }

   TuRenderpassDataSource::Trace([=](TuRenderpassDataSource::TraceContext tctx) {
      setup_incremental_state(tctx, dev);

      uint64_t stage_iid = app_event ?
         tctx.GetDataSourceLocked()->debug_marker_stage(tctx, app_event) :
         state->stage_iids[stage->stage_id];

      auto packet = tctx.NewTracePacket();

      state->gpu_max_timestamp = MAX2(state->gpu_max_timestamp, ts_ns + gpu_ts_offset);

      packet->set_timestamp(stage->start_ts + gpu_ts_offset);
      packet->set_timestamp_clock_id(gpu_clock_id);

      auto event = packet->set_gpu_render_stage_event();
      event->set_event_id(state->event_id++);
      event->set_hw_queue_iid(state->queue_iids[queue_id]);
      event->set_duration(ts_ns - stage->start_ts);
      event->set_stage_iid(stage_iid);
      event->set_context(state->context_iid);
      event->set_submission_id(submission_id);

      if (stage->payload) {
         if (stage->start_payload_function)
            reinterpret_cast<trace_payload_as_extra_func>(stage->start_payload_function)(
               event, stage->payload, nullptr);
      }

      if (payload && payload_as_extra)
         payload_as_extra(event, payload, indirect);
   });

   stage_cleanup(stage);
}

class TuMemoryDataSource : public perfetto::DataSource<TuMemoryDataSource> {
 public:
   void OnSetup(const SetupArgs &) override
   {
   }

   void OnStart(const StartArgs &) override
   {
      PERFETTO_LOG("Memory tracing started");
   }

   void OnStop(const StopArgs &) override
   {
      PERFETTO_LOG("Memory tracing stopped");
   }
};

PERFETTO_DECLARE_DATA_SOURCE_STATIC_MEMBERS(TuMemoryDataSource);
PERFETTO_DEFINE_DATA_SOURCE_STATIC_MEMBERS(TuMemoryDataSource);

struct TuCounterIncrementalState {
   bool was_cleared = true;
};

struct TuCounterDataSourceTraits : public perfetto::DefaultDataSourceTraits {
   using IncrementalStateType = TuCounterIncrementalState;
};

class TuCounterDataSource : public perfetto::DataSource<TuCounterDataSource, TuCounterDataSourceTraits> {
public:
   static constexpr bool kSupportsMultipleInstances = false;

   void OnSetup(const SetupArgs &args) override
   {
      PERFETTO_LOG("TuCounterDataSource::OnSetup()");

      perfetto::protos::pbzero::GpuCounterConfig::Decoder config(
         args.config->gpu_counter_config_raw());

      using CounterSpec = TuCounterState::CounterSpec;
      std::vector<CounterSpec> counter_specs;
      for (auto it = config.counter_names(); it; ++it)
         counter_specs.push_back(CounterSpec { .type = CounterSpec::Type::Name, .name = (*it).ToStdString() });
      for (auto it = config.counter_ids(); it; ++it)
         counter_specs.push_back(CounterSpec { .type = CounterSpec::Type::ID, .id = *it });

      simple_mtx_lock(&tu_counter_state.configuration.mtx);
      state.configuration_id = ++tu_counter_state.configuration.id;
      tu_counter_state.configuration.counter_specs = std::move(counter_specs);
      simple_mtx_unlock(&tu_counter_state.configuration.mtx);
   }

   void OnStart(const StartArgs &) override
   {
      PERFETTO_LOG("TuCounterDataSource::OnStart()");

      simple_mtx_lock(&tu_counter_state.gpu_counter_states.mtx);
      list_for_each_entry(struct tu_perfetto_gpu_counter_state, gcs, &tu_counter_state.gpu_counter_states.list, link)
         tu_counter_state.ApplyCounterState(gcs);
      simple_mtx_unlock(&tu_counter_state.gpu_counter_states.mtx);

      state.running = true;
      u_trace_perfetto_start();
   }

   void OnStop(const StopArgs &) override
   {
      PERFETTO_LOG("TuCounterDataSource::OnStop()");

      simple_mtx_lock(&tu_counter_state.configuration.mtx);
      ++tu_counter_state.configuration.id;
      tu_counter_state.configuration.counter_specs = {};
      simple_mtx_unlock(&tu_counter_state.configuration.mtx);

      simple_mtx_lock(&tu_counter_state.gpu_counter_states.mtx);
      list_for_each_entry(struct tu_perfetto_gpu_counter_state, gcs, &tu_counter_state.gpu_counter_states.list, link)
         tu_counter_state.ApplyCounterState(gcs);
      simple_mtx_unlock(&tu_counter_state.gpu_counter_states.mtx);

      if (state.running) {
         state.running = false;
         u_trace_perfetto_stop();
      }
   }

   static void HandleIncrementalState(TraceContext& tctx, struct tu_perfetto_gpu_counter_state *gcs)
   {
      auto state = tctx.GetIncrementalState();
      if (!state->was_cleared)
         return;

      state->was_cleared = false;

      {
         auto packet = tctx.NewTracePacket();
         packet->set_timestamp_clock_id(perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME);
         packet->set_timestamp(perfetto::base::GetBootTimeNs().count());
         packet->set_sequence_flags(perfetto::protos::pbzero::TracePacket::SEQ_INCREMENTAL_STATE_CLEARED);
      }

      {
         auto packet = tctx.NewTracePacket();
         packet->set_timestamp_clock_id(perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME);
         packet->set_timestamp(perfetto::base::GetBootTimeNs().count());
         packet->set_sequence_flags(perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
         auto event = packet->set_gpu_counter_event();
         auto desc = event->set_counter_descriptor();

         for (unsigned i = 0; i < gcs->perfcntr.num_groups; ++i) {
            auto block = desc->add_blocks();
            block->set_block_id(i);
            block->set_block_capacity(gcs->perfcntr.groups[i].num_counters);
            block->set_name(gcs->perfcntr.groups[i].name);

            auto counter_group = desc->add_counter_groups();
            counter_group->set_group_id(i);
            counter_group->set_name(gcs->perfcntr.groups[i].name);

            for (unsigned j = 0; j < gcs->perfcntr.groups[i].num_countables; ++j) {
               uint32_t counter_id = 1000 * i + j;
               block->add_counter_ids(counter_id);
               counter_group->add_counter_ids(counter_id);
            }
         }

         util_dynarray_foreach(&gcs->counters, struct tu_perfetto_counter_state, counter_state) {
            auto specs = desc->add_specs();
            specs->set_counter_id(counter_state->counter_id);
            specs->add_numerator_units(perfetto::protos::pbzero::GpuCounterDescriptor::NONE);
            specs->set_select_by_default(false);
            specs->set_value_direction(perfetto::protos::pbzero::GpuCounterDescriptor::GpuCounterSpec::VALUE_DIRECTION_BACKWARDS_LOOKING);

            if (counter_state->type == tu_perfetto_counter_type_perfcntr) {
               specs->set_name(std::string(counter_state->perfcntr.group->name) + '.' +
                               std::string(counter_state->perfcntr.countable->name));
            }
         }
      }
   }

   struct CollectedCounters {
      uint32_t configuration_id;
      uint32_t num_counters;
      uint64_t data[0];
   };

   static void TraceCounterValues(TraceContext& tctx, TuCounterDataSource& ds, struct tu_perfetto_gpu_counter_state *gcs, uint64_t timestamp, const CollectedCounters& collected_counters)
   {
      HandleIncrementalState(tctx, gcs);

      ds.state.delta_values.reserve(collected_counters.num_counters);
      ds.state.delta_values.resize(collected_counters.num_counters);
      for (unsigned i = 0; i < collected_counters.num_counters; ++i)
         ds.state.delta_values[i] = collected_counters.data[i] - gcs->samples[i];

      memcpy(gcs->samples, collected_counters.data, sizeof(uint64_t) * collected_counters.num_counters);

      auto packet = tctx.NewTracePacket();
      packet->set_timestamp_clock_id(gpu_clock_id);
      packet->set_timestamp(timestamp);
      packet->set_sequence_flags(perfetto::protos::pbzero::TracePacket::SEQ_NEEDS_INCREMENTAL_STATE);
      auto event = packet->set_gpu_counter_event();

      util_dynarray_foreach(&gcs->counters, struct tu_perfetto_counter_state, counter_state) {
         uint64_t value = counter_state->get_value(counter_state->perfcntr_map, ds.state.delta_values.data());

         auto gpu_counter = event->add_counters();
         gpu_counter->set_counter_id(counter_state->counter_id);
         gpu_counter->set_int_value(int64_t(value));
      }
   }

   struct {
      bool running { false };
      uint32_t configuration_id { 0 };
      std::vector<uint64_t> delta_values;
   } state;
};

PERFETTO_DECLARE_DATA_SOURCE_STATIC_MEMBERS(TuCounterDataSource);
PERFETTO_DEFINE_DATA_SOURCE_STATIC_MEMBERS(TuCounterDataSource);

#ifdef __cplusplus
extern "C" {
#endif

static once_flag tu_perfetto_init_once_flag = ONCE_FLAG_INIT;

static void
tu_perfetto_init_once()
{
   {
      perfetto::DataSourceDescriptor dsd;
#if DETECT_OS_ANDROID
      // Android tooling expects this data source name
      dsd.set_name("gpu.renderstages");
#else
      dsd.set_name("gpu.renderstages.msm");
#endif
      TuRenderpassDataSource::Register(dsd);
   }

   {
      perfetto::DataSourceDescriptor dsd;
      dsd.set_name("gpu.memory.msm");
      TuMemoryDataSource::Register(dsd);
   }

   {
      perfetto::DataSourceDescriptor dsd;
      dsd.set_name("gpu.counters.msm");
      TuCounterDataSource::Register(dsd);
   }
}

void
tu_perfetto_init(void)
{
   call_once(&tu_perfetto_init_once_flag, tu_perfetto_init_once);
}

void
tu_perfetto_emit_clock_sync(const struct tu_perfetto_clocks *clocks)
{
   auto emit_clock_sync = [=](auto tctx) {
      const auto cpu_clock_id = perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME;

      auto packet = tctx.NewTracePacket();
      packet->set_timestamp_clock_id(cpu_clock_id);
      packet->set_timestamp(clocks->cpu);

      auto event = packet->set_clock_snapshot();
      {
         auto clock = event->add_clocks();
         clock->set_clock_id(cpu_clock_id);
         clock->set_timestamp(clocks->cpu);
      }
      {
         auto clock = event->add_clocks();
         clock->set_clock_id(gpu_clock_id);
         clock->set_timestamp(clocks->gpu_ts + clocks->gpu_ts_offset);
      }
   };

   TuRenderpassDataSource::Trace(emit_clock_sync);
   TuCounterDataSource::Trace(emit_clock_sync);
}

uint64_t
tu_perfetto_begin_submit()
{
   return perfetto::base::GetBootTimeNs().count();
}

static struct tu_perfetto_clocks
sync_clocks(struct tu_device *dev,
            const struct tu_perfetto_clocks *gpu_clocks)
{
   struct tu_perfetto_state *state = &dev->perfetto;
   struct tu_perfetto_clocks clocks {};
   if (gpu_clocks) {
      clocks = *gpu_clocks;
   }

   clocks.cpu = perfetto::base::GetBootTimeNs().count();

   if (gpu_clocks) {
      /* TODO: It would be better to use CPU time that comes
       * together with GPU time from the KGSL, but it's not
       * equal to GetBootTimeNs.
       */

      clocks.gpu_ts_offset = MAX2(state->gpu_timestamp_offset, clocks.gpu_ts_offset);
      state->gpu_timestamp_offset = clocks.gpu_ts_offset;
   } else {
      clocks.gpu_ts = 0;
      clocks.gpu_ts_offset = state->gpu_timestamp_offset;

      if (clocks.cpu < state->next_clock_sync_ns)
         return clocks;

      if (tu_device_get_gpu_timestamp(dev, &clocks.gpu_ts)) {
         PERFETTO_ELOG("Could not sync CPU and GPU clocks");
         return {};
      }

      clocks.gpu_ts = tu_device_ticks_to_ns(dev, clocks.gpu_ts);

      /* get cpu timestamp again because tu_device_get_gpu_timestamp can take
       * >100us
       */
      clocks.cpu = perfetto::base::GetBootTimeNs().count();

      uint64_t current_suspend_count = 0;
      /* If we fail to get it we will use a fallback */
      tu_device_get_suspend_count(dev, &current_suspend_count);

      /* GPU timestamp is being reset after suspend-resume cycle.
       * Perfetto requires clock snapshots to be monotonic,
       * so we have to fix-up the time.
       */
      if (current_suspend_count != state->last_suspend_count) {
         state->gpu_timestamp_offset = state->gpu_max_timestamp;
         state->last_suspend_count = current_suspend_count;
      }
      clocks.gpu_ts_offset = state->gpu_timestamp_offset;

      uint64_t gpu_absolute_ts = clocks.gpu_ts + clocks.gpu_ts_offset;

      /* Fallback check, detect non-monotonic cases which would happen
       * if we cannot retrieve suspend count.
       */
      if (state->last_sync_gpu_ts > gpu_absolute_ts) {
         gpu_absolute_ts += (state->gpu_max_timestamp - state->gpu_timestamp_offset);
         state->gpu_timestamp_offset = state->gpu_max_timestamp;
         clocks.gpu_ts = gpu_absolute_ts - state->gpu_timestamp_offset;
      }

      if (state->last_sync_gpu_ts > gpu_absolute_ts) {
         PERFETTO_ELOG("Non-monotonic gpu timestamp detected, bailing out");
         return {};
      }

      state->gpu_max_timestamp = clocks.gpu_ts;
      state->last_sync_gpu_ts = clocks.gpu_ts;
      state->next_clock_sync_ns = clocks.cpu + 30000000;
   }

   return clocks;
}

struct tu_perfetto_clocks
tu_perfetto_end_submit(struct tu_queue *queue,
                       uint32_t submission_id,
                       uint64_t start_ts,
                       struct tu_perfetto_clocks *gpu_clocks)
{
   struct tu_device *dev = queue->device;
   struct tu_perfetto_state *state = &dev->perfetto;
   if (!u_trace_perfetto_active(tu_device_get_u_trace(dev)))
      return {};

   struct tu_perfetto_clocks clocks = sync_clocks(dev, gpu_clocks);

   if (clocks.gpu_ts > 0) {
      mtx_lock(&state->pending_clocks_sync_mtx);
      state->pending_clocks_sync = clocks;
      state->has_pending_clocks_sync = true;
      mtx_unlock(&state->pending_clocks_sync_mtx);
   }

   TuRenderpassDataSource::Trace([=](TuRenderpassDataSource::TraceContext tctx) {
      auto packet = tctx.NewTracePacket();

      packet->set_timestamp(start_ts);
      packet->set_timestamp_clock_id(perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME);

      auto event = packet->set_vulkan_api_event();
      auto submit = event->set_vk_queue_submit();

      submit->set_duration_ns(clocks.cpu - start_ts);
      submit->set_vk_queue(reinterpret_cast<uintptr_t>(queue));
      submit->set_submission_id(submission_id);
   });

   return clocks;
}

struct tu_bin_layout_data *
tu_bin_layout_data_create(const struct tu_cmd_buffer *cmd,
                          uint32_t view_count,
                          const VkOffset2D *fdm_offsets,
                          uint32_t tile_count)
{
   if (!u_trace_enabled(&cmd->device->trace_context))
      return NULL;

   const struct vk_viewport_state *vp = &cmd->vk.dynamic_graphics_state.vp;
   const struct tu_tiling_config *tiling = cmd->state.tiling;

   struct tu_bin_layout_data *data = static_cast<struct tu_bin_layout_data *>(
      ralloc_size(NULL, sizeof(struct tu_bin_layout_data) +
                        tile_count * sizeof(struct tu_tile_config)));
   if (!data) {
      mesa_logw("Failed to allocate memory for Perfetto bin layout.");
      return NULL;
   }

   data->fb_size = (VkExtent2D) {
      .width = cmd->state.framebuffer->width,
      .height = cmd->state.framebuffer->height
   };

   data->bin_size = tiling->tile0;

   assert(vp->viewport_count <= MAX_VIEWPORTS);
   data->viewport_count = vp->viewport_count;
   for (uint32_t i = 0; i < data->viewport_count; i++) {
      float height = vp->viewports[i].height;
      float y = vp->viewports[i].y;

      /* VK_KHR_maintenance1 allows negative height */
      if (height < 0) {
         y += height;
         height = -height;
      }

      data->viewports[i] = (VkRect2D){
         .offset = { .x = static_cast<int32_t>(vp->viewports[i].x), .y = static_cast<int32_t>(y) },
         .extent = {
            .width = static_cast<uint32_t>(vp->viewports[i].width),
            .height = static_cast<uint32_t>(height),
         },
      };
   }

   assert(vp->scissor_count <= MAX_SCISSORS);
   data->scissor_count = vp->scissor_count;
   for (uint32_t i = 0; i < data->scissor_count; i++)
      data->scissors[i] = vp->scissors[i];

   assert(view_count <= MAX_VIEWS);
   data->view_count = view_count;
   data->has_fdm_offsets = fdm_offsets && !cmd->state.rp.shared_viewport;
   if (data->has_fdm_offsets)
      for (uint32_t i = 0; i < view_count; i++)
         data->fdm_offsets[i] = tu_bin_offset(fdm_offsets[i], tiling);

   data->tile_size = tiling->tile0;
   data->tile_count = 0;

   data->valid = true;

   return data;
}

static void
json_append_extent2D(JSON_Object *parent, const char *name, VkExtent2D extent)
{
   JSON_Value *field_v = json_value_init_object();

   JSON_Object *field = json_object(field_v);
   json_object_set_number(field, "width", extent.width);
   json_object_set_number(field, "height", extent.height);
   json_object_set_value(parent, name, field_v);
}

static void
json_append_arr_extent2D(JSON_Array *array, VkExtent2D extent)
{
   JSON_Value *field_v = json_value_init_object();

   JSON_Object *field = json_object(field_v);
   json_object_set_number(field, "width", extent.width);
   json_object_set_number(field, "height", extent.height);
   json_array_append_value(array, field_v);
}

static void
json_append_arr_offset2D(JSON_Array *array, VkOffset2D offset)
{
   JSON_Value *field_v = json_value_init_object();

   JSON_Object *field = json_object(field_v);
   json_object_set_number(field, "x", offset.x);
   json_object_set_number(field, "y", offset.y);
   json_array_append_value(array, field_v);
}

static void
json_append_arr_rect2D(JSON_Array *array, VkRect2D rect)
{
   JSON_Value *field_v = json_value_init_object();

   JSON_Object *field = json_object(field_v);
   json_object_set_number(field, "x", rect.offset.x);
   json_object_set_number(field, "y", rect.offset.y);
   json_object_set_number(field, "width", rect.extent.width);
   json_object_set_number(field, "height", rect.extent.height);
   json_array_append_value(array, field_v);
}

/* This serializes the bin layout and reuses its memory to store the string. */
char *
tu_bin_layout_data_json_serialize(enum u_trace_backend_type backend_type,
                                  const struct tu_bin_layout_data *data)
{
   char *str;
   const bool ret =
      _tu_bin_layout_data_json_serialize_base(backend_type, data, &str);
   if (ret)
      return str;

   const uint32_t version = 1;

   JSON_Value *binInfo_v = json_value_init_object();
   JSON_Object *binInfo = json_object(binInfo_v);

   json_object_set_number(binInfo, "version", static_cast<double>(version));

   json_append_extent2D(binInfo, "fbSize", data->fb_size);
   json_append_extent2D(binInfo, "binSize", data->bin_size);
   json_object_set_number(binInfo, "viewCount", static_cast<double>(data->view_count));

   JSON_Value *viewports_v = json_value_init_array();
   JSON_Array *viewports = json_array(viewports_v);
   for (uint32_t i = 0; i < data->viewport_count; i++)
      json_append_arr_rect2D(viewports, data->viewports[i]);
   json_object_set_value(binInfo, "viewports", viewports_v);

   JSON_Value *scissors_v = json_value_init_array();
   JSON_Array *scissors = json_array(scissors_v);
   for (uint32_t i = 0; i < data->scissor_count; i++)
      json_append_arr_rect2D(scissors, data->scissors[i]);
   json_object_set_value(binInfo, "scissors", scissors_v);

   if (data->has_fdm_offsets) {
      JSON_Value *perViewBinOffset_v = json_value_init_array();
      JSON_Array *perViewBinOffset = json_array(perViewBinOffset_v);
      for (uint32_t view = 0; view < data->view_count; view++)
         json_append_arr_offset2D(perViewBinOffset, data->fdm_offsets[view]);
      json_object_set_value(binInfo, "perViewBinOffset", perViewBinOffset_v);
   }

   JSON_Value *perViewFDMScale_v = json_value_init_array();
   JSON_Array *perViewFDMScale = json_array(perViewFDMScale_v);

   JSON_Value *perViewFDMScale_e_v[MAX_VIEWS];
   JSON_Array *perViewFDMScale_e[MAX_VIEWS];
   for (uint32_t i = 0; i < data->view_count; i++) {
      perViewFDMScale_e_v[i] = json_value_init_array();
      perViewFDMScale_e[i] = json_array(perViewFDMScale_e_v[i]);
   }

   JSON_Value *binCoordinates_v = json_value_init_array();
   JSON_Array *binCoordinates = json_array(binCoordinates_v);

   for (uint32_t i = 0; i < data->tile_count; i++) {
      const struct tu_tile_config *tile = &data->tiles[i];

      json_append_arr_rect2D(binCoordinates, (VkRect2D) {
         .offset = {
            .x = tile->pos.x * data->tile_size.width,
            .y = tile->pos.y * data->tile_size.height,
         },
         .extent = {
            .width = tile->sysmem_extent.width * data->tile_size.width,
            .height = tile->sysmem_extent.height * data->tile_size.height,
         },
      });

      for (uint32_t view = 0; view < data->view_count; view++) {
         VkExtent2D fdm_scale;
         if (!(tile->visible_views & BITFIELD_BIT(view)))
            fdm_scale = (VkExtent2D) { 0, 0 };
         else
            fdm_scale = tile->frag_areas[view];

         json_append_arr_extent2D(perViewFDMScale_e[view], fdm_scale);
      }
   }

   json_object_set_value(binInfo, "binCoordinates", binCoordinates_v);

   for (uint32_t view = 0; view < data->view_count; view++)
      json_array_append_value(perViewFDMScale, perViewFDMScale_e_v[view]);
   json_object_set_value(binInfo, "perViewFDMScale", perViewFDMScale_v);

   size_t size = json_serialization_size(binInfo_v);
   char *serialized = static_cast<char *>(ralloc_size(NULL, size));

   json_serialize_to_buffer(binInfo_v, serialized, size);
   json_value_free(binInfo_v);

   return serialized;
}

/*
 * Trace callbacks, called from u_trace once the timestamps from GPU have been
 * collected.
 *
 * The default "extra" funcs are code-generated into tu_tracepoints_perfetto.h
 * and just take the tracepoint's args and add them as name/value pairs in the
 * perfetto events.  This file can usually just map a tu_perfetto_* to
 * stage_start/end with a call to that codegenned "extra" func.  But you can
 * also provide your own entrypoint and extra funcs if you want to change that
 * mapping.
 */

#define CREATE_EVENT_CALLBACK(event_name, stage_id)                                 \
   void tu_perfetto_start_##event_name(                                             \
      struct tu_device *dev, uint64_t ts_ns, uint16_t tp_idx,                       \
      const void *flush_data, const struct trace_start_##event_name *payload,       \
      const void *indirect_data, const void *counters_data)                         \
   {                                                                                \
      stage_start(                                                                  \
         dev, ts_ns, stage_id, payload, sizeof(*payload), indirect_data,            \
         (trace_payload_as_extra_func) &trace_payload_as_extra_start_##event_name); \
   }                                                                                \
                                                                                    \
   void tu_perfetto_end_##event_name(                                               \
      struct tu_device *dev, uint64_t ts_ns, uint16_t tp_idx,                       \
      const void *flush_data, const struct trace_end_##event_name *payload,         \
      const void *indirect_data, const void *counters_data)                         \
   {                                                                                \
      stage_end(                                                                    \
         dev, ts_ns, stage_id, NULL, flush_data, payload, indirect_data,            \
         (trace_payload_as_extra_func) &trace_payload_as_extra_end_##event_name);   \
   }

#define CREATE_STICKY_WARNING_EVENT_CALLBACK(event_name, stage_id)                                                     \
   void tu_perfetto_##event_name(struct tu_device *dev, uint64_t ts_ns, uint16_t tp_idx, const void *flush_data,       \
                                 const struct trace_##event_name *payload, const void *indirect_data,                  \
                                 const void *counters_data)                                                            \
   {                                                                                                                   \
      stage_start(dev, ts_ns, stage_id, payload, sizeof(*payload), indirect_data,                                      \
                  (trace_payload_as_extra_func) & trace_payload_as_extra_##event_name);                                \
   }

CREATE_EVENT_CALLBACK(cmd_buffer, CMD_BUFFER_STAGE_ID)
CREATE_EVENT_CALLBACK(secondary_cmd_buffer, SECONDARY_CMD_BUFFER_STAGE_ID)
CREATE_EVENT_CALLBACK(render_pass, RENDER_PASS_STAGE_ID)
CREATE_EVENT_CALLBACK(binning_ib, BINNING_STAGE_ID)
CREATE_EVENT_CALLBACK(concurrent_binning_ib, CONCURRENT_BINNING_STAGE_ID)
CREATE_EVENT_CALLBACK(concurrent_binning_barrier, CONCURRENT_BINNING_BARRIER_STAGE_ID)
CREATE_EVENT_CALLBACK(draw_ib_gmem, GMEM_STAGE_ID)
CREATE_EVENT_CALLBACK(draw_ib_sysmem, BYPASS_STAGE_ID)
CREATE_EVENT_CALLBACK(draw, DRAW_STAGE_ID)
CREATE_EVENT_CALLBACK(compute, COMPUTE_STAGE_ID)
CREATE_EVENT_CALLBACK(compute_indirect, COMPUTE_STAGE_ID)
CREATE_EVENT_CALLBACK(generic_clear, GENERIC_CLEAR_STAGE_ID)
CREATE_EVENT_CALLBACK(gmem_clear, CLEAR_GMEM_STAGE_ID)
CREATE_EVENT_CALLBACK(sysmem_clear, CLEAR_SYSMEM_STAGE_ID)
CREATE_EVENT_CALLBACK(sysmem_clear_all, CLEAR_SYSMEM_STAGE_ID)
CREATE_EVENT_CALLBACK(gmem_load, GMEM_LOAD_STAGE_ID)
CREATE_EVENT_CALLBACK(gmem_store, GMEM_STORE_STAGE_ID)
CREATE_EVENT_CALLBACK(sysmem_resolve, SYSMEM_RESOLVE_STAGE_ID)
CREATE_EVENT_CALLBACK(custom_resolve, CUSTOM_RESOLVE_STAGE_ID)
CREATE_EVENT_CALLBACK(blit_image, BLIT_STAGE_ID)
CREATE_EVENT_CALLBACK(clear_color_image, CLEAR_COLOR_IMAGE_STAGE_ID)
CREATE_EVENT_CALLBACK(clear_depth_stencil_image, CLEAR_DEPTH_STENCIL_IMAGE_STAGE_ID)
CREATE_EVENT_CALLBACK(copy_buffer_to_image, COPY_BUFFER_TO_IMAGE_STAGE_ID)
CREATE_EVENT_CALLBACK(copy_image, COPY_IMAGE_STAGE_ID)
CREATE_EVENT_CALLBACK(copy_image_to_buffer, COPY_IMAGE_TO_BUFFER_STAGE_ID)
CREATE_EVENT_CALLBACK(fill_buffer, FILL_BUFFER_STAGE_ID)
CREATE_EVENT_CALLBACK(copy_buffer, COPY_BUFFER_STAGE_ID)
CREATE_EVENT_CALLBACK(update_buffer, UPDATE_BUFFER_STAGE_ID)
CREATE_EVENT_CALLBACK(resolve_image, RESOLVE_IMAGE_STAGE_ID)
CREATE_EVENT_CALLBACK(slow_clear_lrz, SLOW_CLEAR_LRZ_STAGE_ID)
CREATE_EVENT_CALLBACK(disable_lrz, DISABLE_LRZ_STAGE_ID)
CREATE_STICKY_WARNING_EVENT_CALLBACK(warning_slow_clear_lrz, WARNING_SLOW_CLEAR_LRZ_STAGE_ID)
CREATE_STICKY_WARNING_EVENT_CALLBACK(warning_depth_image_no_lrz, WARNING_DEPTH_IMAGE_NO_LRZ_STAGE_ID)
CREATE_STICKY_WARNING_EVENT_CALLBACK(warning_lrz_disabled, WARNING_LRZ_DISABLED_STAGE_ID)
CREATE_STICKY_WARNING_EVENT_CALLBACK(warning_lrz_write_disabled, WARNING_LRZ_WRITE_DISABLED_STAGE_ID)
CREATE_STICKY_WARNING_EVENT_CALLBACK(warning_fdm_force_disabled, WARNING_FDM_FORCE_DISABLED_STAGE_ID)

void
tu_perfetto_start_cmd_buffer_annotation(
   struct tu_device *dev,
   uint64_t ts_ns,
   uint16_t tp_idx,
   const void *flush_data,
   const struct trace_start_cmd_buffer_annotation *payload,
   const void *indirect_data,
   const void *counters_data)
{
   /* No extra func necessary, the only arg is in the end payload.*/
   stage_start(dev, ts_ns, CMD_BUFFER_ANNOTATION_STAGE_ID, payload,
               sizeof(*payload), NULL);
}

void
tu_perfetto_end_cmd_buffer_annotation(
   struct tu_device *dev,
   uint64_t ts_ns,
   uint16_t tp_idx,
   const void *flush_data,
   const struct trace_end_cmd_buffer_annotation *payload,
   const void *indirect_data,
   const void *counters_data)
{
   /* Pass the payload string as the app_event, which will appear right on the
    * event block, rather than as metadata inside.
    */
   stage_end(dev, ts_ns, CMD_BUFFER_ANNOTATION_STAGE_ID, payload->str, flush_data,
             payload, NULL);
}

void
tu_perfetto_start_cmd_buffer_annotation_rp(
   struct tu_device *dev,
   uint64_t ts_ns,
   uint16_t tp_idx,
   const void *flush_data,
   const struct trace_start_cmd_buffer_annotation_rp *payload,
   const void *indirect_data,
   const void *counters_data)
{
   /* No extra func necessary, the only arg is in the end payload.*/
   stage_start(dev, ts_ns, CMD_BUFFER_ANNOTATION_RENDER_PASS_STAGE_ID,
               payload, sizeof(*payload), NULL);
}

void
tu_perfetto_end_cmd_buffer_annotation_rp(
   struct tu_device *dev,
   uint64_t ts_ns,
   uint16_t tp_idx,
   const void *flush_data,
   const struct trace_end_cmd_buffer_annotation_rp *payload,
   const void *indirect_data,
   const void *counters_data)
{
   /* Pass the payload string as the app_event, which will appear right on the
    * event block, rather than as metadata inside.
    */
   stage_end(dev, ts_ns, CMD_BUFFER_ANNOTATION_RENDER_PASS_STAGE_ID,
             payload->str, flush_data, payload, NULL);
}

void
tu_perfetto_collect_counters(
   struct tu_device *dev,
   uint64_t ts_ns,
   uint16_t tp_idx,
   const void *flush_data,
   const struct trace_collect_counters *payload,
   const void *indirect_data,
   const void *counters_data)
{
   struct tu_perfetto_state *state = &dev->perfetto;
   auto *trace_flush_data =
      static_cast<const struct tu_u_trace_submission_data *>(flush_data);
   auto *collected_counters = (const TuCounterDataSource::CollectedCounters *)counters_data;

   if (!counters_data)
      return;

   if (state->has_pending_clocks_sync) {
      mtx_lock(&state->pending_clocks_sync_mtx);
      struct tu_perfetto_clocks clocks = state->pending_clocks_sync;
      state->has_pending_clocks_sync = false;
      mtx_unlock(&state->pending_clocks_sync_mtx);

      tu_perfetto_emit_clock_sync(&clocks);
   }

   uint64_t timestamp = ts_ns + trace_flush_data->gpu_ts_offset;
   state->gpu_max_timestamp = MAX2(state->gpu_max_timestamp, timestamp);

   TuCounterDataSource::Trace([=](TuCounterDataSource::TraceContext tctx) {
      auto ds = tctx.GetDataSourceLocked();
      if (!ds)
         return;

      simple_mtx_lock(&state->gpu_counter_state.mtx);

      if (state->gpu_counter_state.configuration_id != ds->state.configuration_id ||
          state->gpu_counter_state.configuration_id != collected_counters->configuration_id) {
         simple_mtx_unlock(&state->gpu_counter_state.mtx);
         return;
      }

      assert(collected_counters->num_counters ==
         util_dynarray_num_elements(&state->gpu_counter_state.perfcntrs, struct tu_perfetto_perfcntr_state));

      if (payload->flags & TU_TRACE_COUNTERS_INIT_SAMPLES) {
         memcpy(state->gpu_counter_state.samples, collected_counters->data,
                sizeof(uint64_t) * collected_counters->num_counters);
      }

      TuCounterDataSource::TraceCounterValues(tctx, *ds, &state->gpu_counter_state, timestamp, *collected_counters);

      simple_mtx_unlock(&state->gpu_counter_state.mtx);
   });
}


static void
log_mem(struct tu_device *dev, struct tu_buffer *buffer, struct tu_image *image,
        perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::Operation op)
{
   TuMemoryDataSource::Trace([=](TuMemoryDataSource::TraceContext tctx) {
      auto packet = tctx.NewTracePacket();

      packet->set_timestamp(perfetto::base::GetBootTimeNs().count());
      packet->set_timestamp_clock_id(perfetto::protos::pbzero::BUILTIN_CLOCK_BOOTTIME);

      auto event = packet->set_vulkan_memory_event();

      event->set_timestamp(perfetto::base::GetBootTimeNs().count());
      event->set_operation(op);
      event->set_pid(getpid());

      if (buffer) {
         event->set_source(perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::SOURCE_BUFFER);
         event->set_memory_size(buffer->vk.size);
         if (buffer->vk.device_address)
            event->set_memory_address(buffer->vk.device_address);
      } else {
         assert(image);
         event->set_source(perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::SOURCE_IMAGE);
         event->set_memory_size(image->layout[0].size);
         if (image->iova)
            event->set_memory_address(image->iova);
      }

   });
}

void
tu_perfetto_log_create_buffer(struct tu_device *dev, struct tu_buffer *buffer)
{
   log_mem(dev, buffer, NULL, perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::OP_CREATE);
}

void
tu_perfetto_log_bind_buffer(struct tu_device *dev, struct tu_buffer *buffer)
{
   log_mem(dev, buffer, NULL, perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::OP_BIND);
}

void
tu_perfetto_log_destroy_buffer(struct tu_device *dev, struct tu_buffer *buffer)
{
   log_mem(dev, buffer, NULL, buffer->bo ?
      perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::OP_DESTROY_BOUND :
      perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::OP_DESTROY);
}

void
tu_perfetto_log_create_image(struct tu_device *dev, struct tu_image *image)
{
   log_mem(dev, NULL, image, perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::OP_CREATE);
}

void
tu_perfetto_log_bind_image(struct tu_device *dev, struct tu_image *image)
{
   log_mem(dev, NULL, image, perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::OP_BIND);
}

void
tu_perfetto_log_destroy_image(struct tu_device *dev, struct tu_image *image)
{
   log_mem(dev, NULL, image, image->mem ?
      perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::OP_DESTROY_BOUND :
      perfetto::protos::pbzero::perfetto_pbzero_enum_VulkanMemoryEvent::OP_DESTROY);
}



void
tu_perfetto_set_debug_utils_object_name(struct tu_device *dev, const VkDebugUtilsObjectNameInfoEXT *pNameInfo)
{
   TuRenderpassDataSource::Trace([=](auto tctx) {
      /* Do we need this for SEQ_INCREMENTAL_STATE_CLEARED for the object name to stick? */
      setup_incremental_state(tctx, dev);

      tctx.GetDataSourceLocked()->SetDebugUtilsObjectNameEXT(tctx, pNameInfo);
   });
}

void
tu_perfetto_refresh_debug_utils_object_name(struct tu_device *dev, const struct vk_object_base *object)
{
   TuRenderpassDataSource::Trace([=](auto tctx) {
      /* Do we need this for SEQ_INCREMENTAL_STATE_CLEARED for the object name to stick? */
      setup_incremental_state(tctx, dev);

      tctx.GetDataSourceLocked()->RefreshSetDebugUtilsObjectNameEXT(tctx, object);
   });
}

#ifdef __cplusplus
}
#endif
