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

static inline void
etna_blit_set_state_addr(const struct etna_blit_emitter *emitter,
                         uint32_t state, const struct etna_blit_addr *addr)
{
   etna_cs_emit_load_state(emitter->cs, state >> 2, 1, false);
   emitter->emit_addr(emitter->data, addr);
}

#ifdef __cplusplus
}
#endif
