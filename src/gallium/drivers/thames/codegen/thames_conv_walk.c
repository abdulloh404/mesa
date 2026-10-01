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
   if (operation->conv.tile.triggered) {
      thames_emit_tile_event_wait(emitter);
      if (!last)
         thames_conv_emit_tile_pulse(emitter, subgraph, operation);
   } else {
      thames_conv_emit_tile_fill(emitter, subgraph, operation, chunk);
   }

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
   } else if (conv->tile.triggered) {
      looped_chunks--;
      last = full;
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

#define CONV_STRIDED_BIAS_STEP  (THAMES_CONV_MMA_VECTOR * (unsigned)sizeof(int32_t))
#define CONV_STRIDED_SCALE_STEP THAMES_CONV_MMA_VECTOR

static unsigned
conv_calc_strided_weight_step(const struct thames_conv *conv)
{
   return THAMES_CONV_BANK_ROWS * conv->panel_pitch;
}

static unsigned
conv_calc_strided_store_step(const struct thames_conv *conv,
                             const struct thames_tensor *output)
{
   return THAMES_CONV_BANK_ROWS * thames_tensor_get_plane_stride(output);
}

static void
emit_strided_chunk(struct thames_emitter *emitter,
                   const struct thames_conv *conv,
                   const struct conv_chunk *chunk,
                   const struct thames_tensor *output)
{
   const unsigned weight_step = conv_calc_strided_weight_step(conv);
   const unsigned store_step = conv_calc_strided_store_step(conv, output);
   unsigned loop;

   thames_units_fill_tile(emitter, chunk->tile_read, chunk->tile_write, chunk->tile_vectors);

   EMIT(MVKU32(L1, 0x0u, CONV_REG_GROUP_INDEX));

   loop = thames_emit_position(emitter);
   thames_conv_emit_body(emitter, chunk);
   EMIT(ADDD_I(D1, CONV_REG_WEIGHT_BASE, weight_step, CONV_REG_WEIGHT_BASE));
   EMIT(ADDD_I(D1, CONV_REG_BIAS_BASE, CONV_STRIDED_BIAS_STEP, CONV_REG_BIAS_BASE));
   EMIT(ADDD_I(D1, CONV_REG_SCALE_BASE, CONV_STRIDED_SCALE_STEP, CONV_REG_SCALE_BASE));
   EMIT(ADDD_I(D1, CONV_REG_STORE_BASE, store_step, CONV_REG_STORE_BASE));
   EMIT(ADDW_I(D1, CONV_REG_GROUP_INDEX, 0x1u, CONV_REG_GROUP_INDEX));
   EMIT(MVKU32(L1, conv->channel_groups, CONV_REG_GROUP_COUNT));
   EMIT(CMPGTW(L1, CONV_REG_GROUP_COUNT, CONV_REG_GROUP_INDEX, A0));
   thames_emit_loop_end(emitter, loop);
}

void
thames_conv_emit_strided(struct thames_emitter *emitter,
                         const struct thames_operation *operation,
                         const struct conv_chunk *chunks,
                         const struct thames_tensor *input,
                         const struct thames_tensor *output)
{
   const struct thames_conv *conv = &operation->conv;
   const struct conv_chunk *full = &chunks[CONV_CHUNK_FULL];
   const unsigned groups = conv->channel_groups;
   const unsigned weight_step = conv_calc_strided_weight_step(conv);
   const unsigned store_step = conv_calc_strided_store_step(conv, output);
   const unsigned input_row_pitch = thames_tensor_get_row_pitch(input);
   const int row_advance = (int)(conv->chunk_rows * output->shape.width);
   const int weight_reset = -(int)(groups * weight_step);
   const int bias_reset = -(int)(groups * CONV_STRIDED_BIAS_STEP);
   const int scale_reset = -(int)(groups * CONV_STRIDED_SCALE_STEP);
   const int chunk_store = row_advance - (int)(groups * store_step);
   const unsigned chunk_read = conv->chunk_rows * conv->window.stride_height * input_row_pitch;
   unsigned loop;

   EMIT(MVKU32(L1, 0x0u, CONV_REG_CHUNK_INDEX));
   EMIT(MVKU32(L1, conv->full_chunks, CONV_REG_CHUNK_COUNT));

   loop = thames_emit_position(emitter);
   emit_strided_chunk(emitter, conv, full, output);
   EMIT(ADDD_I(D1, CONV_REG_WEIGHT_BASE, weight_reset, CONV_REG_WEIGHT_BASE));
   EMIT(ADDD_I(D1, CONV_REG_BIAS_BASE, bias_reset, CONV_REG_BIAS_BASE));
   EMIT(ADDD_I(D1, CONV_REG_SCALE_BASE, scale_reset, CONV_REG_SCALE_BASE));
   EMIT(ADDD_I(D1, CONV_REG_STORE_BASE, chunk_store, CONV_REG_STORE_BASE));
   EMIT(ADDD_I(D1, CONV_REG_READ_BASE, chunk_read, CONV_REG_READ_BASE));
   EMIT(ADDW_I(D1, CONV_REG_CHUNK_INDEX, 0x1u, CONV_REG_CHUNK_INDEX));
   EMIT(CMPGTW(L1, CONV_REG_CHUNK_COUNT, CONV_REG_CHUNK_INDEX, A0));
   thames_emit_loop_end(emitter, loop);

   if (conv->remainder_rows)
      emit_strided_chunk(emitter, conv, &chunks[CONV_CHUNK_REMAINDER], output);

   thames_conv_emit_closes(emitter);
}
