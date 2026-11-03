/*
 * Copyright © 2026 Mecha Systems Pvt Ltd
 * SPDX-License-Identifier: MIT
 */

#ifndef H_ETNAVIV_TIMESTAMP
#define H_ETNAVIV_TIMESTAMP

#include <stdbool.h>
#include <stdint.h>

#include "pipe/p_state.h"

/* Stall and PROBE dump of one sample, in 32-bit words */
#define ETNA_TIMESTAMP_SAMPLE_SIZE 8

struct etna_cmd_stream;
struct etna_context;

struct etna_timestamp_samples {
   struct pipe_resource *prsc;
   unsigned offset;
};

bool
etna_timestamp_samples_alloc(struct etna_context *ctx, uint32_t size,
                             struct etna_timestamp_samples *samples);

void
etna_timestamp_samples_free(struct etna_timestamp_samples *samples);

void
etna_timestamp_samples_emit(struct etna_cmd_stream *stream,
                            const struct etna_timestamp_samples *samples,
                            uint32_t offset);

uint32_t
etna_timestamp_samples_read(const struct etna_timestamp_samples *samples,
                            uint32_t offset);

#endif
