/*
 * Copyright © 2026 Mecha Systems Pvt Ltd
 * SPDX-License-Identifier: MIT
 */

#include "etnaviv_timestamp.h"

#include <unistd.h>

#include "c11/threads.h"
#include "util/libsync.h"
#include "util/list.h"
#include "util/os_file.h"
#include "util/timespec.h"
#include "util/u_atomic.h"
#include "util/u_inlines.h"
#include "util/u_memory.h"

#include "etnaviv_context.h"
#include "etnaviv_emit.h"
#include "etnaviv_resource.h"
#include "etnaviv_screen.h"

#define ETNA_TIMESTAMP_UNWRITTEN 0xffffffffu
#define ETNA_TIMESTAMP_FETCH_RECORDS 32

struct etna_timestamp_ref {
   struct pipe_reference reference;
   struct list_head node;
   mtx_t lock;

   struct etna_timestamp_samples samples;
   int fence_fd;

   bool resolved;
   uint32_t fence;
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

static const struct etna_job_record *
job_history_record(const struct etna_screen *screen, uint64_t seq)
{
   const struct etna_job_record *r = &screen->job_records[seq % ETNA_SCREEN_JOB_RECORDS];

   return r->seq == seq ? r : NULL;
}

/* The kernel records the jobs of the fd from the first call on */
static void
job_history_start(struct etna_screen *screen)
{
   struct etna_job_history history = { 0 };

   if (!p_atomic_read(&screen->job_history_started) &&
       !etna_gpu_get_job_history(screen->gpu, &history))
      p_atomic_set(&screen->job_history_started, true);
}

static bool
job_history_fetch(struct etna_screen *screen)
{
   struct etna_job_record records[ETNA_TIMESTAMP_FETCH_RECORDS];
   struct etna_job_history history;

   do {
      history = (struct etna_job_history) {
         .since_seq = screen->job_last_seq,
         .count = ARRAY_SIZE(records),
         .records = records,
      };

      if (etna_gpu_get_job_history(screen->gpu, &history))
         return false;

      for (unsigned i = 0; i < history.count; i++) {
         screen->job_records[records[i].seq % ETNA_SCREEN_JOB_RECORDS] = records[i];
         screen->job_last_seq = records[i].seq;
      }
   } while (history.count && screen->job_last_seq != history.last_seq);

   return true;
}

/* Returns the rate of the job in cycles per ns, 0 if there is none */
static double
job_history_rate(const struct etna_screen *screen, uint32_t fence)
{
   for (uint64_t seq = screen->job_last_seq; seq; seq--) {
      const struct etna_job_record *r = job_history_record(screen, seq);

      if (!r)
         return 0.0;

      if (r->fence == fence)
         return (double)r->core_rate / NSEC_PER_SEC;

      /* the jobs of one fd are done in submit order */
      if ((int32_t)(r->fence - fence) < 0)
         return 0.0;
   }

   return 0.0;
}

struct etna_timestamp_ref *
etna_timestamp_ref_get(struct etna_context *ctx)
{
   if (ctx->timestamp_ref)
      return ctx->timestamp_ref;

   job_history_start(ctx->screen);

   struct etna_timestamp_ref *ref = CALLOC_STRUCT(etna_timestamp_ref);
   if (!ref)
      return NULL;

   if (!etna_timestamp_samples_alloc(ctx, sizeof(uint32_t), &ref->samples)) {
      FREE(ref);
      return NULL;
   }

   pipe_reference_init(&ref->reference, 1);
   mtx_init(&ref->lock, mtx_plain);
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
   mtx_destroy(&ref->lock);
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

   ref->fence = etna_cmd_stream_timestamp(ctx->stream);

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

static bool
ref_resolve_locked(struct etna_screen *screen, struct etna_timestamp_ref *ref,
                   bool wait)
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

      if (job_history_fetch(screen))
         ref->cycles_per_ns = job_history_rate(screen, ref->fence);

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

/* A ref can be resolved from more than one thread. A caller that does not
 * wait does not block on one that waits for the job.
 */
bool
etna_timestamp_ref_resolve(struct etna_screen *screen,
                           struct etna_timestamp_ref *ref, bool wait)
{
   if (wait)
      mtx_lock(&ref->lock);
   else if (mtx_trylock(&ref->lock) != thrd_success)
      return false;

   const bool resolved = ref_resolve_locked(screen, ref, wait);

   mtx_unlock(&ref->lock);

   return resolved;
}

/* False if etna_timestamp_ref_to_ns(..) falls back to the fence time */
bool
etna_timestamp_ref_converts(const struct etna_timestamp_ref *ref,
                            uint32_t cycles)
{
   return cycles != ETNA_TIMESTAMP_UNWRITTEN && ref->cycles_per_ns > 0.0;
}

uint64_t
etna_timestamp_ref_to_ns(const struct etna_timestamp_ref *ref, uint32_t cycles)
{
   if (!etna_timestamp_ref_converts(ref, cycles))
      return ref->ns;

   const uint32_t before = ref->cycles - cycles;

   return ref->ns - (uint64_t)(before / ref->cycles_per_ns);
}
