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
struct etna_screen;
struct etna_timestamp_ref;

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

struct etna_timestamp_ref *
etna_timestamp_ref_get(struct etna_context *ctx);

void
etna_timestamp_ref_reference(struct etna_timestamp_ref **dst,
                             struct etna_timestamp_ref *src);

struct etna_timestamp_ref *
etna_timestamp_flush_begin(struct etna_context *ctx);

void
etna_timestamp_flush_end(struct etna_context *ctx,
                         struct etna_timestamp_ref *ref, int *fence_fd,
                         bool keep);

void
etna_timestamp_pending_release(struct etna_context *ctx);

bool
etna_timestamp_ref_resolve(struct etna_screen *screen,
                           struct etna_timestamp_ref *ref, bool wait);

bool
etna_timestamp_ref_converts(const struct etna_timestamp_ref *ref,
                            uint32_t cycles);

uint64_t
etna_timestamp_ref_to_ns(const struct etna_timestamp_ref *ref, uint32_t cycles);

#endif
