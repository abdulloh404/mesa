/*
 * Copyright © 2026 Mecha Systems Pvt Ltd
 * SPDX-License-Identifier: MIT
 */

#include "etnaviv_timestamp.h"

#include <unistd.h>

#include "util/libsync.h"
#include "util/list.h"
#include "util/os_file.h"
#include "util/os_time.h"
#include "util/timespec.h"
#include "util/u_inlines.h"
#include "util/u_memory.h"

#include "etnaviv_context.h"
#include "etnaviv_emit.h"
#include "etnaviv_resource.h"
#include "etnaviv_screen.h"

#define ETNA_TIMESTAMP_UNWRITTEN 0xffffffffu

struct etna_timestamp_ref {
   struct pipe_reference reference;
   struct list_head node;

   struct etna_timestamp_samples samples;
   int fence_fd;

   bool resolved;
   uint64_t submit_ns;
   uint32_t cycles;
   uint64_t ns;
   double cycles_per_ns;
};

bool
etna_timestamp_samples_alloc(struct etna_context *ctx, uint32_t size,
                             struct etna_timestamp_samples *samples)
{
   samples->prsc = NULL;
   u_suballocator_alloc(&ctx->timestamp_sample_alloc, size, 8,
                        &samples->offset, &samples->prsc);

   return samples->prsc != NULL;
}

void
etna_timestamp_samples_free(struct etna_timestamp_samples *samples)
{
   pipe_resource_reference(&samples->prsc, NULL);
}

static uint32_t *
sample_ptr(const struct etna_timestamp_samples *samples, uint32_t offset)
{
   struct etna_bo *bo = etna_buffer_resource(samples->prsc)->bo;

   return (uint32_t *)((uint8_t *)etna_bo_map(bo) + samples->offset + offset);
}

void
etna_timestamp_samples_emit(struct etna_cmd_stream *stream,
                            const struct etna_timestamp_samples *samples,
                            uint32_t offset)
{
   const struct etna_reloc reloc = {
      .bo = etna_buffer_resource(samples->prsc)->bo,
      .flags = ETNA_RELOC_WRITE,
      .offset = samples->offset + offset,
   };

   ASSERTED const uint32_t start = etna_cmd_stream_offset(stream);

   *sample_ptr(samples, offset) = ETNA_TIMESTAMP_UNWRITTEN;

   etna_stall(stream, SYNC_RECIPIENT_FE, SYNC_RECIPIENT_PE);
   /* counter 7 of the HI module counts the core clock cycles */
   etna_emit_probe(stream, PROBE_MODULE_HI0, 7, &reloc);
   assert(etna_cmd_stream_offset(stream) - start <= ETNA_TIMESTAMP_SAMPLE_SIZE);
}

uint32_t
etna_timestamp_samples_read(const struct etna_timestamp_samples *samples,
                            uint32_t offset)
{
   return *sample_ptr(samples, offset);
}

enum fence_state {
   FENCE_ERROR,
   FENCE_PENDING,
   FENCE_SIGNALED,
};

static enum fence_state
fence_query(int fence_fd, uint64_t *ns)
{
   struct sync_fence_info fence = {0};
   struct sync_file_info info = {
      .num_fences = 1,
      .sync_fence_info = (uintptr_t)&fence,
   };

   if (fence_fd < 0 || ioctl(fence_fd, SYNC_IOC_FILE_INFO, &info) ||
       info.num_fences != 1)
      return FENCE_ERROR;

   *ns = fence.timestamp_ns;

   if (fence.status < 0)
      return FENCE_ERROR;

   return fence.status ? FENCE_SIGNALED : FENCE_PENDING;
}

static const struct etna_clock_record *
clock_history_record(const struct etna_screen *screen, uint64_t seq)
{
   const struct etna_clock_record *r = &screen->clock_records[seq % ETNA_SCREEN_CLOCK_RECORDS];

   return r->seq == seq ? r : NULL;
}

static bool
clock_history_fetch(struct etna_screen *screen)
{
   struct etna_clock_record records[ETNA_SCREEN_CLOCK_RECORDS];
   struct etna_clock_history history;

   do {
      history = (struct etna_clock_history) {
         .since_seq = screen->clock_last_seq,
         .count = ETNA_SCREEN_CLOCK_RECORDS,
         .records = records,
      };

      if (etna_gpu_get_clock_history(screen->gpu, &history))
         return false;

      for (unsigned i = 0; i < history.count; i++) {
         screen->clock_records[records[i].seq % ETNA_SCREEN_CLOCK_RECORDS] = records[i];
         screen->clock_last_seq = records[i].seq;
      }
   } while (history.count && screen->clock_last_seq != history.last_seq);

   return true;
}

/* Returns the rate of the job in cycles per ns, 0 if there is none */
static double
clock_history_rate(const struct etna_screen *screen, uint64_t submit_ns,
                   uint64_t fence_ns)
{
   uint64_t rate = 0;

   for (uint64_t seq = screen->clock_last_seq; seq; seq--) {
      const struct etna_clock_record *r = clock_history_record(screen, seq);

      if (!r)
         return 0.0;

      if (r->begin_ns > fence_ns)
         continue;

      if (!rate) {
         if (r->end_ns > fence_ns || !r->rate)
            return 0.0;
         rate = r->rate;
      }

      if (r->end_ns <= submit_ns)
         break;

      if (r->flags & ETNA_CLOCK_RECORD_BUSY)
         return 0.0;
   }

   return (double)rate / NSEC_PER_SEC;
}

struct etna_timestamp_ref *
etna_timestamp_ref_get(struct etna_context *ctx)
{
   if (ctx->timestamp_ref)
      return ctx->timestamp_ref;

   struct etna_timestamp_ref *ref = CALLOC_STRUCT(etna_timestamp_ref);
   if (!ref)
      return NULL;

   if (!etna_timestamp_samples_alloc(ctx, sizeof(uint32_t), &ref->samples)) {
      FREE(ref);
      return NULL;
   }

   pipe_reference_init(&ref->reference, 1);
   ref->fence_fd = -1;
   ctx->timestamp_ref = ref;

   return ref;
}

static void
ref_destroy(struct etna_timestamp_ref *ref)
{
   if (ref->fence_fd >= 0)
      close(ref->fence_fd);

   etna_timestamp_samples_free(&ref->samples);
   FREE(ref);
}

void
etna_timestamp_ref_reference(struct etna_timestamp_ref **dst,
                             struct etna_timestamp_ref *src)
{
   struct etna_timestamp_ref *old = *dst;

   if (pipe_reference(old ? &old->reference : NULL,
                      src ? &src->reference : NULL))
      ref_destroy(old);

   *dst = src;
}

struct etna_timestamp_ref *
etna_timestamp_flush_begin(struct etna_context *ctx)
{
   struct etna_timestamp_ref *ref = ctx->timestamp_ref;

   if (!ref)
      return NULL;

   ctx->timestamp_ref = NULL;
   ETNA_CONTEXT_ATOMIC_EMIT(ctx);
   /* The sample goes into the end reserve, a forced flush here would recurse
    * into etna_flush(..)
    */
   etna_cmd_stream_use_end_reserve(ctx->stream);
   etna_timestamp_samples_emit(ctx->stream, &ref->samples, 0);
   ref->submit_ns = os_time_get_nano();

   return ref;
}

/* Resolves the refs of the jobs that are done */
static void
pending_resolve(struct etna_context *ctx)
{
   list_for_each_entry_safe(struct etna_timestamp_ref, pending, &ctx->timestamp_pending, node) {
      struct etna_timestamp_ref *ref = pending;

      if (!etna_timestamp_ref_resolve(ctx->screen, ref, false))
         break;

      list_del(&ref->node);
      etna_timestamp_ref_reference(&ref, NULL);
   }
}

void
etna_timestamp_pending_release(struct etna_context *ctx)
{
   list_for_each_entry_safe(struct etna_timestamp_ref, pending, &ctx->timestamp_pending, node) {
      struct etna_timestamp_ref *ref = pending;

      list_del(&ref->node);
      etna_timestamp_ref_reference(&ref, NULL);
   }
}

void
etna_timestamp_flush_end(struct etna_context *ctx,
                         struct etna_timestamp_ref *ref, int *fence_fd,
                         bool keep)
{
   pending_resolve(ctx);

   if (!ref)
      return;

   if (*fence_fd >= 0) {
      if (keep) {
         ref->fence_fd = os_dupfd_cloexec(*fence_fd);
      } else {
         ref->fence_fd = *fence_fd;
         *fence_fd = -1;
      }
   }

   list_addtail(&ref->node, &ctx->timestamp_pending);
}

bool
etna_timestamp_ref_resolve(struct etna_screen *screen,
                           struct etna_timestamp_ref *ref, bool wait)
{
   if (ref->resolved)
      return true;

   uint64_t ns = 0;
   enum fence_state state = fence_query(ref->fence_fd, &ns);

   if (state == FENCE_PENDING) {
      if (!wait)
         return false;

      sync_wait(ref->fence_fd, -1);
      state = fence_query(ref->fence_fd, &ns);
   }

   const uint32_t cycles = etna_timestamp_samples_read(&ref->samples, 0);

   ref->cycles = cycles;
   ref->ns = ns;

   if (state == FENCE_SIGNALED && cycles != ETNA_TIMESTAMP_UNWRITTEN) {
      simple_mtx_lock(&screen->clock_lock);

      if (clock_history_fetch(screen))
         ref->cycles_per_ns = clock_history_rate(screen, ref->submit_ns, ns);

      simple_mtx_unlock(&screen->clock_lock);
   }

   /* The fence is of no use once its time is taken */
   if (ref->fence_fd >= 0) {
      close(ref->fence_fd);
      ref->fence_fd = -1;
   }

   ref->resolved = true;

   return true;
}

uint64_t
etna_timestamp_ref_to_ns(const struct etna_timestamp_ref *ref, uint32_t cycles)
{
   if (cycles == ETNA_TIMESTAMP_UNWRITTEN || !(ref->cycles_per_ns > 0.0))
      return ref->ns;

   const uint32_t before = ref->cycles - cycles;

   return ref->ns - (uint64_t)(before / ref->cycles_per_ns);
}
