/*
 * Copyright © 2026 Mecha Systems Pvt Ltd
 * SPDX-License-Identifier: MIT
 */

#include "etnaviv_timestamp.h"

#include "util/u_inlines.h"

#include "etnaviv_context.h"
#include "etnaviv_emit.h"
#include "etnaviv_resource.h"

#define ETNA_TIMESTAMP_UNWRITTEN 0xffffffffu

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
