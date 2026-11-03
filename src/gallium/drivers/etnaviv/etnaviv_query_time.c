/*
 * Copyright © 2026 Mecha Systems Pvt Ltd
 * SPDX-License-Identifier: MIT
 */

#include "util/u_memory.h"

#include "etnaviv_context.h"
#include "etnaviv_query_time.h"
#include "etnaviv_screen.h"
#include "etnaviv_timestamp.h"

enum {
   SLOT_BEGIN,
   SLOT_END,
   SLOT_COUNT,
};

struct etna_time_query {
   struct etna_query base;

   struct etna_timestamp_samples samples;
   struct etna_timestamp_ref *ref[SLOT_COUNT];

   bool ready;
   uint64_t result;
};

static inline struct etna_time_query *
etna_time_query(struct etna_query *q)
{
   return (struct etna_time_query *)q;
}

static void
release_query(struct etna_time_query *tq)
{
   for (unsigned i = 0; i < SLOT_COUNT; i++)
      etna_timestamp_ref_reference(&tq->ref[i], NULL);

   etna_timestamp_samples_free(&tq->samples);
}

static void
reset_query(struct etna_context *ctx, struct etna_time_query *tq)
{
   release_query(tq);
   tq->ready = false;
   etna_timestamp_samples_alloc(ctx, SLOT_COUNT * sizeof(uint32_t), &tq->samples);
}

static void
emit_sample(struct etna_context *ctx, struct etna_time_query *tq,
            unsigned slot)
{
   if (!tq->samples.prsc)
      return;

   etna_cmd_stream_reserve(ctx->stream, ETNA_TIMESTAMP_SAMPLE_SIZE);
   ETNA_CONTEXT_ATOMIC_EMIT(ctx);
   etna_timestamp_samples_emit(ctx->stream, &tq->samples, slot * sizeof(uint32_t));
   etna_timestamp_ref_reference(&tq->ref[slot], etna_timestamp_ref_get(ctx));
}

static void
etna_time_destroy_query(struct etna_context *ctx, struct etna_query *q)
{
   struct etna_time_query *tq = etna_time_query(q);

   release_query(tq);
   FREE(tq);
}

static void
etna_time_begin_query(struct etna_context *ctx, struct etna_query *q)
{
   struct etna_time_query *tq = etna_time_query(q);

   if (q->type != PIPE_QUERY_TIME_ELAPSED)
      return;

   reset_query(ctx, tq);
   emit_sample(ctx, tq, SLOT_BEGIN);
}

static void
etna_time_end_query(struct etna_context *ctx, struct etna_query *q)
{
   struct etna_time_query *tq = etna_time_query(q);

   if (q->type == PIPE_QUERY_TIMESTAMP)
      reset_query(ctx, tq);

   emit_sample(ctx, tq, SLOT_END);
}

static bool
resolve_slot(struct etna_context *ctx, struct etna_time_query *tq,
             unsigned slot, bool wait, uint64_t *ns)
{
   struct etna_timestamp_ref *ref = tq->ref[slot];

   if (!ref) {
      *ns = 0;
      return true;
   }

   if (ref == ctx->timestamp_ref)
      etna_flush(&ctx->base, NULL, 0, true);

   if (!etna_timestamp_ref_resolve(ctx->screen, ref, wait))
      return false;

   const uint32_t cycles = etna_timestamp_samples_read(&tq->samples, slot * sizeof(uint32_t));
   *ns = etna_timestamp_ref_to_ns(ref, cycles);

   return true;
}

static bool
etna_time_get_query_result(struct etna_context *ctx, struct etna_query *q,
                           bool wait, union pipe_query_result *result)
{
   struct etna_time_query *tq = etna_time_query(q);

   if (!tq->ready) {
      uint64_t begin = 0, end;

      if (!resolve_slot(ctx, tq, SLOT_END, wait, &end))
         return false;

      if (q->type == PIPE_QUERY_TIME_ELAPSED &&
          !resolve_slot(ctx, tq, SLOT_BEGIN, wait, &begin))
         return false;

      tq->result = end > begin ? end - begin : 0;
      tq->ready = true;
      release_query(tq);
   }

   result->u64 = tq->result;

   return true;
}

static const struct etna_query_funcs time_query_funcs = {
   .destroy_query = etna_time_destroy_query,
   .begin_query = etna_time_begin_query,
   .end_query = etna_time_end_query,
   .get_query_result = etna_time_get_query_result,
};

struct etna_query *
etna_time_create_query(struct etna_context *ctx, unsigned query_type)
{
   if (!ctx->screen->base.caps.query_timestamp || ctx->compute_only)
      return NULL;

   switch (query_type) {
   case PIPE_QUERY_TIMESTAMP:
   case PIPE_QUERY_TIME_ELAPSED:
      break;
   default:
      return NULL;
   }

   struct etna_time_query *tq = CALLOC_STRUCT(etna_time_query);
   if (!tq)
      return NULL;

   tq->base.funcs = &time_query_funcs;
   tq->base.type = query_type;

   return &tq->base;
}
