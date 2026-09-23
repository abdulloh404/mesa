/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "../thames_ml.h"
#include "thames_codegen.h"
#include "thames_conv_priv.h"
#include "thames_emit.h"
#include "thames_units.h"

#include "asm/assembler.h"

static void
emit_chunk(struct thames_emitter *emitter,
           const struct thames_subgraph *subgraph,
           const struct thames_operation *operation,
           const struct conv_chunk *chunk, bool last)
{
   thames_conv_emit_tile_fill(emitter, subgraph, operation, chunk);

   thames_conv_emit_body(emitter, chunk);
}

void
thames_conv_emit_pointwise(struct thames_emitter *emitter,
                           const struct thames_subgraph *subgraph,
                           const struct thames_operation *operation,
                           const struct conv_chunk *chunks)
{
   const struct thames_conv *conv = &operation->conv;
   const struct conv_chunk *full = &chunks[CONV_CHUNK_FULL];
   const struct conv_chunk *last = NULL;
   unsigned looped_chunks = conv->full_chunks;
   unsigned loop;

   if (conv->remainder_pixels) {
      last = &chunks[CONV_CHUNK_REMAINDER];
   }

   EMIT(MVKU32(L1, 0x0u, CONV_REG_CHUNK_INDEX));
   EMIT(MVKU32(L1, looped_chunks, CONV_REG_CHUNK_COUNT));

   loop = thames_emit_position(emitter);
   emit_chunk(emitter, subgraph, operation, full, false);
   EMIT(ADDD_I(D1, CONV_REG_READ_BASE, conv->chunk_pixels, CONV_REG_READ_BASE));
   EMIT(ADDD_I(D1, CONV_REG_TILE_BASE, conv->chunk_pixels, CONV_REG_TILE_BASE));
   EMIT(ADDD_I(D1, CONV_REG_STORE_BASE, conv->chunk_pixels, CONV_REG_STORE_BASE));
   EMIT(ADDW_I(D1, CONV_REG_CHUNK_INDEX, 0x1u, CONV_REG_CHUNK_INDEX));
   EMIT(CMPGTW(L1, CONV_REG_CHUNK_COUNT, CONV_REG_CHUNK_INDEX, A0));
   thames_emit_loop_end(emitter, loop);

   if (last)
      emit_chunk(emitter, subgraph, operation, last, true);

   thames_conv_emit_closes(emitter);
}

void
thames_conv_emit_windowed(struct thames_emitter *emitter,
                          const struct thames_subgraph *subgraph,
                          const struct thames_operation *operation,
                          const struct conv_chunk *chunks)
{
   const struct conv_chunk *chunk = &chunks[CONV_CHUNK_FULL];

   thames_conv_emit_tile_fill(emitter, subgraph, operation, chunk);
   thames_conv_emit_body(emitter, chunk);

   thames_conv_emit_closes(emitter);
}
