/*
 * Copyright © 2026 Igalia S.L.
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdint.h>

#include "etna_cs_encode.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ETNA_BLIT_ACCESS_READ  (1 << 0)
#define ETNA_BLIT_ACCESS_WRITE (1 << 1)

struct etna_blit_addr {
   void *bo;
   uint32_t offset;
   uint32_t access; /* ETNA_BLIT_ACCESS_* */
};

struct etna_blit_emitter {
   struct etna_cs *cs;
   void (*emit_addr)(void *data, const struct etna_blit_addr *addr);
   void *data;
};

struct etna_yuv_plane {
   struct etna_blit_addr addr;
   uint32_t stride;
};

struct etna_yuv_tile_op {
   struct etna_yuv_plane planes[3];
   struct etna_yuv_plane dst;
   uint32_t width;
   uint32_t height;
   uint32_t format;
};

/* The engines take positions and sizes as 16 bit fields */
#define ETNA_BLIT_MAX_COORD 0xffff

/* A position and a size fit their fields, and so does the last texel */
static inline bool
etna_blit_range_valid(uint32_t pos, uint32_t size)
{
   return pos <= ETNA_BLIT_MAX_COORD && size <= ETNA_BLIT_MAX_COORD &&
          pos + size <= ETNA_BLIT_MAX_COORD + 1;
}

static inline void
etna_blit_set_state_addr(const struct etna_blit_emitter *emitter,
                         uint32_t state, const struct etna_blit_addr *addr)
{
   etna_cs_emit_load_state(emitter->cs, state >> 2, 1, false);
   emitter->emit_addr(emitter->data, addr);
}

static inline void
etna_blit_emit_yuv_plane(const struct etna_blit_emitter *emitter,
                         const struct etna_yuv_plane *plane, uint32_t base,
                         uint32_t stride)
{
   if (!plane->addr.bo)
      return;

   etna_blit_set_state_addr(emitter, base, &plane->addr);
   etna_cs_set_state(emitter->cs, stride, plane->stride);
}

#ifdef __cplusplus
}
#endif
