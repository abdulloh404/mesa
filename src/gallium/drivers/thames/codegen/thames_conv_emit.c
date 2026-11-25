/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <inttypes.h>

#include "../thames_ml.h"
#include "../thames_transfer.h"
#include "thames_codegen.h"
#include "thames_conv_priv.h"
#include "thames_emit.h"
#include "thames_kernel_buffer.h"
#include "thames_units.h"

#include "asm/assembler.h"

#define CONV_WARMUP_INTERLEAVES 3u

#define CONV_DELAY_RECEIVE 3u

#define CONV_DELAY_LEAD 3u

#define CONV_HWAOPEN_BIAS_LOW  0x8u
#define CONV_HWAOPEN_BIAS_HIGH 0x9u
#define CONV_HWAOPEN_SCALE     0xau
#define CONV_HWAOPEN_SHIFT     0xbu

#define CONV_CONFIGS_OFFSET(field) ((uint32_t)offsetof(struct conv_configs, field))

static void
set_loop_branch(struct thames_emitter *emitter, unsigned loop)
{
   thames_emit_patch_branch(emitter, thames_emit_position(emitter) - 1, loop);
}

static unsigned
count_tiles(const struct thames_conv *conv)
{
   if (conv->remainder_pixels)
      return conv->full_chunks + 1u;

   return conv->full_chunks;
}

static unsigned
calc_tile_row_size(const struct thames_conv *conv)
{
   return conv_calc_pixel_blocks(conv->chunk_pixels) * THAMES_CONV_MMA_VECTOR;
}

bool
thames_conv_can_walk_tiles(const struct thames_conv *conv)
{
   if (conv->walk != CONV_WALK_POINTWISE)
      return false;

   if (count_tiles(conv) < 2u)
      return false;

   return calc_tile_row_size(conv) <= UINT16_MAX;
}

unsigned
thames_conv_calc_walk_overread(const struct thames_operation *operation,
                               const struct thames_tensor *input)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane_stride = thames_tensor_get_plane_stride(input);
   const unsigned reach = (operation->ifm.channels - 1u) * plane_stride +
                          (count_tiles(conv) - 1u) * conv->chunk_pixels +
                          calc_tile_row_size(conv);
   const unsigned image_size = thames_tensor_get_image_size(input);

   if (reach <= image_size)
      return 0;

   return reach - image_size;
}

static void
transfer_tile(struct thames_subgraph *subgraph,
              const struct thames_operation *operation,
              const struct thames_tensor *input)
{
   const struct thames_conv *conv = &operation->conv;
   const struct thames_address_range tile_data = thames_conv_get_tile_data(conv);
   struct thames_transfer transfer = {
      .source.region = input->address_range.region,
      .source.offset = input->address_range.offset,
      .source.row_pitch = thames_tensor_get_plane_stride(input),
      .destination.region = tile_data.region,
      .destination.offset = tile_data.offset,
      .destination.row_pitch = conv->tile_pitch,
      .row_size = calc_tile_row_size(conv),
      .rows = operation->ifm.channels,
      .channel = conv->tile.channel,
      .triggered = true,
      .group_start = conv->tile.group_start,
   };

   if (conv->tile.triggered) {
      transfer.tiles = count_tiles(conv);
      transfer.source.tile_step = conv->chunk_pixels;
      transfer.destination.tile_step = conv->chunk_pixels;
   }

   util_dynarray_append(&subgraph->transfers, transfer);
}

void
thames_conv_emit_tile_pulse(struct thames_emitter *emitter,
                            const struct thames_subgraph *subgraph,
                            const struct thames_operation *operation)
{
   thames_transfer_emit_trigger(emitter, subgraph, operation->conv.tile.channel);
}

void
thames_conv_emit_tile_fill(struct thames_emitter *emitter,
                           const struct thames_subgraph *subgraph,
                           const struct thames_operation *operation,
                           const struct conv_chunk *chunk)
{
   assert(!operation->conv.tile.triggered);

   if (operation->conv.tile.transferred) {
      thames_transfer_emit_trigger(emitter, subgraph,
                                   operation->conv.tile.channel);
      thames_transfer_emit_wait(emitter, subgraph, operation->conv.tile.channel,
                                operation->conv.tile.queued_behind);
   } else {
      thames_units_fill_tile(emitter, chunk->tile_read, chunk->tile_write, chunk->tile_vectors);
   }
}

static void
emit_opens(struct thames_emitter *emitter, const struct conv_chunk *chunk)
{
   EMIT(ADDD_I(D1, THAMES_REG_CONSTANTS_BASE, chunk->configs, THAMES_UNITS_REG_CONFIGS_BASE));

   EMIT(ADDD_I(D1, CONV_REG_WEIGHT_BASE, 0x0u, CONV_REG_WEIGHT_CURSOR));

   EMIT(ADDD_I(D1, CONV_REG_TILE_BASE, chunk->activations_offset, CONV_REG_ACTIVATIONS_CURSOR));

   THAMES_UNITS_OPEN_SE0(CONV_CONFIGS_OFFSET(weights_template), CONV_REG_WEIGHT_CURSOR);
   thames_units_open_mma(emitter, CONV_CONFIGS_OFFSET(mma_config), CONV_CONFIGS_OFFSET(mma_offset));

   if (chunk->padded) {
      EMIT(MVKU32(L2, chunk->fill, B0));
      EMIT(MVC(S1X, B0, THAMES_UNITS_REG_SE1_FILL));
   }

   THAMES_UNITS_OPEN_SE1(CONV_CONFIGS_OFFSET(activations_template), CONV_REG_ACTIVATIONS_CURSOR);

   EMIT(ADDD_I(D1, CONV_REG_BIAS_BASE, 0x0u, CONV_REG_BIAS_TABLE));
   EMIT(ADDD_I(D1, CONV_REG_SCALE_BASE, 0x0u, CONV_REG_SCALE_ROW));
   EMIT(ADDD_I(D1, CONV_REG_SCALE_BASE, chunk->shift_gap, CONV_REG_SHIFT_ROW));

   EMIT(MVKU32(L1, 0x0u, CONV_REG_ZERO));
   EMIT(MVKU32(L1, 0x1u, CONV_REG_ONE));
   thames_units_open_bias_table(emitter, CONV_CONFIGS_OFFSET(bias_table_template));
   thames_units_open_scale_table(emitter, CONV_CONFIGS_OFFSET(scale_table_template));

   thames_units_open_paced_store(emitter, CONV_CONFIGS_OFFSET(store_template));
}

static void
emit_preload(struct thames_emitter *emitter)
{
   unsigned loop;

   EMIT(MVKU32(L1, CONV_PRELOAD_ROWS, CONV_REG_LOOP_COUNT));

   EMIT(UNPROT(0x1u, 1u));
   EMIT(ADDD_I(D1, CONV_REG_LOOP_COUNT, -1, CONV_REG_LOOP_COUNT));

   loop = thames_emit_position(emitter);
   EMIT(HWALDB(L2, SE1PP, 1u));
   EMIT(ADDW_I_P(PRED(CONV_REG_LOOP_COUNT), D1, CONV_REG_LOOP_COUNT, (-1), CONV_REG_LOOP_COUNT, 1u));
   EMIT(B_P(PRED(CONV_REG_LOOP_COUNT), B1, 0, 0u));
   set_loop_branch(emitter, loop);

   EMIT(PROTCLR());
}

static void
emit_open_bias_and_scale(struct thames_emitter *emitter)
{
   EMIT(CMPEQW_I(L1, CONV_REG_ZERO, 0, CONV_REG_OPEN_BIAS_PREDICATE, 0u));

   EMIT(VLD8W_PI_P(PRED(CONV_REG_OPEN_BIAS_PREDICATE), D1, CONV_REG_BIAS_TABLE, SA1, CONV_REG_BIAS0, 1u));
   EMIT(CMPEQW_I(L1, CONV_REG_ONE, 1, CONV_REG_OPEN_SCALE_PREDICATE, 0u));

   EMIT(VLD32B_SA_P(PRED(CONV_REG_OPEN_SCALE_PREDICATE), D1, CONV_REG_SCALE_ROW, SA3, CONV_REG_SCALE, 0u));

   EMIT(VLD8W_PI_P(PRED(CONV_REG_OPEN_BIAS_PREDICATE), D1, CONV_REG_BIAS_TABLE, SA1, CONV_REG_BIAS1, 0u));

   EMIT(VLD32B_SA_PI_P(PRED(CONV_REG_OPEN_SCALE_PREDICATE), D1, CONV_REG_SHIFT_ROW, SA3, CONV_REG_SHIFT, 0u));

   EMIT(VLD8W_PI_P(PRED(CONV_REG_OPEN_BIAS_PREDICATE), D1, CONV_REG_BIAS_TABLE, SA1, CONV_REG_BIAS2, 0u));

   EMIT(VLD8W_PI_P(PRED(CONV_REG_OPEN_BIAS_PREDICATE), D1, CONV_REG_BIAS_TABLE, SA1, CONV_REG_BIAS3, 0u));

   EMIT(HWAOPEN_P(PRED(CONV_REG_OPEN_SCALE_PREDICATE), L2, CONV_REG_SCALE, CONV_REG_SCALE, CONV_HWAOPEN_SCALE, MMA0, 0u));

   EMIT(HWAOPEN_P(PRED(CONV_REG_OPEN_SCALE_PREDICATE), L2, CONV_REG_SHIFT, CONV_REG_SHIFT, CONV_HWAOPEN_SHIFT, MMA0, 0u));

   EMIT(HWAOPEN_P(PRED(CONV_REG_OPEN_BIAS_PREDICATE), L2, CONV_REG_BIAS1, CONV_REG_BIAS0, CONV_HWAOPEN_BIAS_LOW, MMA0, 0u));

   EMIT(HWAOPEN_P(PRED(CONV_REG_OPEN_BIAS_PREDICATE), L2, CONV_REG_BIAS3, CONV_REG_BIAS2, CONV_HWAOPEN_BIAS_HIGH, MMA0, 0u));
}

static void
emit_warmup(struct thames_emitter *emitter)
{
   const int seed_step = -(int)(CONV_RAMP_TRANSFERS + CONV_WARMUP_INTERLEAVES + 1u);
   unsigned loop;

   EMIT(MVKU32(L1, CONV_WARMUP_OPERATIONS, CONV_REG_LOOP_COUNT));
   EMIT(UNPROT(0x1u));

   for (unsigned i = 0; i < CONV_RAMP_TRANSFERS; i++) {
      EMIT(HWAOPXFER(S1, 1u));
      EMIT(HWALDAB(L2, 0u));
   }

   for (unsigned i = 0; i < CONV_WARMUP_INTERLEAVES - 1u; i++) {
      EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_DISCARD, 1u));
      EMIT(HWAOPXFER(S1, 1u));
      EMIT(HWALDAB(L2, 0u));
   }

   EMIT(ADDD_I(D1, CONV_REG_LOOP_COUNT, seed_step, CONV_REG_LOOP_COUNT, 1u));
   EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_DISCARD, 1u));
   EMIT(HWAOPXFER(S1, 1u));
   EMIT(HWALDAB(L2, 0u));

   loop = thames_emit_position(emitter);
   EMIT(ADDW_I_P(PRED(CONV_REG_LOOP_COUNT), D1, CONV_REG_LOOP_COUNT, (-1), CONV_REG_LOOP_COUNT, 1u));
   EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_DISCARD, 1u));
   EMIT(HWAOPXFER(S1, 1u));
   EMIT(HWALDAB(L2, 1u));
   EMIT(B_P(PRED(CONV_REG_LOOP_COUNT), B1, 0, 0u));
   set_loop_branch(emitter, loop);

   for (unsigned i = 0; i < CONV_RAMP_TRANSFERS; i++)
      EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_DISCARD));

   thames_emit_nop(emitter, CONV_DELAY_RECEIVE);
   EMIT(PROT());
}

static void
emit_reopen_scale(struct thames_emitter *emitter)
{
   EMIT(HWAOPEN_P(PRED(CONV_REG_GROUP_SCALE_PREDICATE), L2, CONV_REG_SCALE, CONV_REG_SCALE, CONV_HWAOPEN_SCALE, MMA0, 1u));
   EMIT(ADDW_I(D1, CONV_REG_OPEN_SCALE_PREDICATE, -1, CONV_REG_OPEN_SCALE_PREDICATE, 0u));

   EMIT(HWAOPEN_P(PRED(CONV_REG_GROUP_SCALE_PREDICATE), L2, CONV_REG_SHIFT, CONV_REG_SHIFT, CONV_HWAOPEN_SHIFT, MMA0, 0u));
}

static void
emit_load_bias(struct thames_emitter *emitter)
{
   EMIT(CMPEQW_I(L1, CONV_REG_ZERO, 0, CONV_REG_GROUP_BIAS_PREDICATE, 0u));

   EMIT(VLD8W_PI_P(PRED(CONV_REG_GROUP_BIAS_PREDICATE), D1, CONV_REG_BIAS_TABLE, SA1, CONV_REG_BIAS0, 0u));

   EMIT(VLD8W_PI_P(PRED(CONV_REG_GROUP_BIAS_PREDICATE), D1, CONV_REG_BIAS_TABLE, SA1, CONV_REG_BIAS1, 1u));
   EMIT(MV(D2, CONV_REG_STORE_COUNT, CONV_REG_LOOP_COUNT, 0u));

   EMIT(VLD8W_PI_P(PRED(CONV_REG_GROUP_BIAS_PREDICATE), D1, CONV_REG_BIAS_TABLE, SA1, CONV_REG_BIAS2, 0u));

   EMIT(VLD8W_PI_P(PRED(CONV_REG_GROUP_BIAS_PREDICATE), D1, CONV_REG_BIAS_TABLE, SA1, CONV_REG_BIAS3, 0u));
}

static void
emit_group_lead(struct thames_emitter *emitter)
{
   EMIT(UNPROT(0x1u));

   for (unsigned i = 0; i < CONV_LEAD_OPERATIONS; i++) {
      EMIT(HWAOP(S1, LDA, 1u));
      EMIT(HWALDAB(L2, 0u));
   }

   thames_emit_nop(emitter, CONV_DELAY_LEAD);
   EMIT(PROT());
}

static void
emit_ramp(struct thames_emitter *emitter, unsigned skipped_stores)
{
   const int seed_step = -(int)(skipped_stores + 1u);
   ASSERTED unsigned ramp_start;

   thames_emit_keep_span_in_fetch_packet(emitter, CONV_RAMP_WORDS, CONV_STEADY_WORDS);

   ramp_start = thames_emit_position(emitter);

   EMIT(UNPROT(0x1u));

   for (unsigned i = 0; i < CONV_RAMP_TRANSFERS; i++) {
      EMIT(HWAOPXFERB(S1, 1u));
      EMIT(HWALDAB(L2, 0u));
   }

   for (unsigned i = 0; i < CONV_RAMP_RECEIVES - 1u; i++) {
      EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_RESULT, 1u));
      EMIT(HWAOPXFERB(S1, 1u));
      EMIT(HWALDAB(L2, 0u));
   }

   EMIT(ADDD_I(D2, CONV_REG_LOOP_COUNT, seed_step, CONV_REG_LOOP_COUNT, 1u));
   EMIT(MV(D1, CONV_REG_GROUP_STORE_ORIGIN, CONV_REG_STORE_CURSOR, 1u));
   EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_RESULT, 1u));
   EMIT(HWAOPXFERB(S1, 1u));
   EMIT(HWALDAB(L2, 0u));

   assert((thames_emit_position(emitter) - ramp_start) == CONV_RAMP_WORDS);
}

static void
emit_steady(struct thames_emitter *emitter)
{
   unsigned loop = thames_emit_position(emitter);

   assert(thames_emit_span_fits_fetch_packet(emitter, 0u, CONV_STEADY_WORDS));

   EMIT(VST32B_SA(D2, CONV_REG_RESULT, CONV_REG_STORE_CURSOR, 1u));
   EMIT(ADDW_I_P(PRED(CONV_REG_LOOP_COUNT), D1, CONV_REG_LOOP_COUNT, (-1), CONV_REG_LOOP_COUNT, 1u));
   EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_RESULT, 1u));
   EMIT(HWAOPXFERB(S1, 1u));
   EMIT(HWALDAB(L2, 1u));
   EMIT(B_P(PRED(CONV_REG_LOOP_COUNT), B1, 0, 0u));
   set_loop_branch(emitter, loop);

   assert((thames_emit_position(emitter) - loop) == CONV_STEADY_WORDS);
}

static void
emit_drain_close(struct thames_emitter *emitter, unsigned receives)
{
   for (unsigned i = 0; i < receives; i++) {
      EMIT(VST32B_SA(D2, CONV_REG_RESULT, CONV_REG_STORE_CURSOR, 1u));
      EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_RESULT, 0u));
   }

   for (unsigned i = 0; i < CONV_DRAIN_STORES; i++)
      EMIT(VST32B_SA(D2, CONV_REG_RESULT, CONV_REG_STORE_CURSOR, 0u));

   EMIT(PROT());
}

static void
emit_drain(struct thames_emitter *emitter)
{
   EMIT(MV(D1, CONV_REG_STORE_CURSOR, CONV_REG_GROUP_STORE_ORIGIN, 1u));
   EMIT(VST32B_SA(D2, CONV_REG_RESULT, CONV_REG_STORE_CURSOR, 1u));
   EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_RESULT, 0u));

   emit_drain_close(emitter, CONV_DRAIN_RECEIVES - 1u);
}

static void
emit_group_drain(struct thames_emitter *emitter)
{
   EMIT(MV(D1, CONV_REG_STORE_CURSOR, CONV_REG_GROUP_STORE_ORIGIN, 1u));
   EMIT(VST32B_SA(D2, CONV_REG_RESULT, CONV_REG_STORE_CURSOR, 1u));
   EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_RESULT, 1u));
   EMIT(HWAXFER(L1, CMAT, MMA_ANY, 0u));

   for (unsigned i = 1; i < CONV_GROUP_DRAIN_TRANSFERS; i++) {
      EMIT(VST32B_SA(D2, CONV_REG_RESULT, CONV_REG_STORE_CURSOR, 1u));
      EMIT(HWARCVS(S2, 0x0, MMA0, CONV_REG_RESULT, 1u));
      EMIT(HWAXFER(L1, CMAT, MMA_ANY, 0u));
   }

   emit_drain_close(emitter, CONV_DRAIN_RECEIVES);
}

static void
emit_reopen_bias(struct thames_emitter *emitter)
{
   EMIT(CMPEQW_I(L1, CONV_REG_ZERO, 0, CONV_REG_GROUP_BIAS_PREDICATE, 1u));
   EMIT(CMPEQW_I(S1, CONV_REG_ONE, 1, CONV_REG_GROUP_SCALE_PREDICATE, 0u));

   EMIT(HWAOPEN_P(PRED(CONV_REG_GROUP_BIAS_PREDICATE), L2, CONV_REG_BIAS1, CONV_REG_BIAS0, CONV_HWAOPEN_BIAS_LOW, MMA0, 1u));
   EMIT(VLD32B_SA_P(PRED(CONV_REG_GROUP_SCALE_PREDICATE), D1, CONV_REG_SCALE_ROW, SA3, CONV_REG_SCALE, 0u));

   EMIT(VLD32B_SA_PI_P(PRED(CONV_REG_GROUP_SCALE_PREDICATE), D1, CONV_REG_SHIFT_ROW, SA3, CONV_REG_SHIFT, 1u));
   EMIT(HWAOPEN_P(PRED(CONV_REG_GROUP_BIAS_PREDICATE), L2, CONV_REG_BIAS3, CONV_REG_BIAS2, CONV_HWAOPEN_BIAS_HIGH, MMA0, 0u));
}

static void
emit_group_loop(struct thames_emitter *emitter, const struct conv_chunk *chunk)
{
   unsigned loop;

   EMIT(MVKU32(L1, 0x1u, CONV_REG_GROUP_INDEX));

   loop = thames_emit_position(emitter);
   emit_reopen_scale(emitter);
   emit_load_bias(emitter);
   emit_group_lead(emitter);
   emit_ramp(emitter, chunk->skipped_stores);
   emit_steady(emitter);
   emit_group_drain(emitter);
   emit_reopen_bias(emitter);

   EMIT(ADDW_I(D1, CONV_REG_GROUP_INDEX, 0x1u, CONV_REG_GROUP_INDEX));
   EMIT(MVKU32(L1, chunk->groups, CONV_REG_GROUP_COUNT));
   EMIT(CMPGTW(L1, CONV_REG_GROUP_COUNT, CONV_REG_GROUP_INDEX, A0));
   thames_emit_loop_end(emitter, loop);
}

static void
emit_groups(struct thames_emitter *emitter, const struct conv_chunk *chunk)
{
   EMIT(ADDW_I(D1, CONV_REG_OPEN_SCALE_PREDICATE, -1, CONV_REG_OPEN_SCALE_PREDICATE));
   thames_emit_nop(emitter, 1u);
   emit_load_bias(emitter);

   EMIT(MV(D1, THAMES_REG_PARAMS_BASE, CONV_REG_PARAMS_BACKUP));
   EMIT(MV(D1, CONV_REG_STORE_BASE, CONV_REG_GROUP_STORE_ORIGIN));

   emit_ramp(emitter, chunk->skipped_stores);
   emit_steady(emitter);

   if (chunk->groups == 1u)
      emit_drain(emitter);
   else
      emit_group_drain(emitter);

   emit_reopen_bias(emitter);

   if (chunk->groups > 1u)
      emit_group_loop(emitter, chunk);

   EMIT(SACLOSE(C2, 0u));
   EMIT(SACLOSE(C2, 0x1u));
   EMIT(SACLOSE(C2, 0x2u));
   EMIT(SACLOSE(C2, 0x3u));

   EMIT(MV(D1, CONV_REG_PARAMS_BACKUP, THAMES_REG_PARAMS_BASE));
}

static void
emit_bases(struct thames_emitter *emitter,
           const struct thames_subgraph *subgraph,
           const struct thames_operation *operation,
           const struct thames_tensor *input,
           const struct thames_tensor *output,
           const struct conv_slice *slice)
{
   const struct thames_conv *conv = &operation->conv;
   const int store_bias = -(int)((conv->input_banks - 1u) * THAMES_CONV_BANK_ROWS);
   const struct thames_address_range tile_data = thames_conv_get_tile_data(conv);
   const unsigned bias_row_size = CONV_BIAS_ROW * (unsigned)sizeof(int32_t);
   const unsigned first_channel = conv_calc_slice_first_channel(slice);
   const unsigned bias_offset = conv->coefs.bias_offset + slice->first_group * bias_row_size;
   const unsigned scale_offset = conv->coefs.scale_offset + first_channel;
   struct thames_address_range store = output->address_range;

   store.offset += first_channel * thames_tensor_get_plane_stride(output);

   THAMES_EMIT_ADDRESS_RANGE_BASE(CONV_REG_WEIGHT_BASE, &conv->panel.range);
   EMIT(ADDD_I(D1, THAMES_REG_CONSTANTS_BASE, bias_offset, CONV_REG_BIAS_BASE));
   EMIT(ADDD_I(D1, THAMES_REG_CONSTANTS_BASE, scale_offset, CONV_REG_SCALE_BASE));
   THAMES_EMIT_ADDRESS_RANGE_BASE(CONV_REG_READ_BASE, &input->address_range);
   THAMES_EMIT_ADDRESS_RANGE_BASE(CONV_REG_TILE_BASE, &tile_data);
   THAMES_EMIT_ADDRESS_RANGE_BASE(CONV_REG_STORE_BASE, &store);

   if (conv->input_banks > 1u)
      EMIT(ADDD_I(D1, CONV_REG_STORE_BASE, store_bias, CONV_REG_STORE_BASE));
}

void
thames_conv_emit_body(struct thames_emitter *emitter,
                      const struct conv_chunk *chunk)
{
   emit_opens(emitter, chunk);
   EMIT(MVKU32(L1, chunk->stores, CONV_REG_STORE_COUNT));
   emit_preload(emitter);
   emit_open_bias_and_scale(emitter);
   emit_warmup(emitter);
   emit_groups(emitter, chunk);
}

void
thames_conv_emit_closes(struct thames_emitter *emitter)
{
   EMIT(SECLOSE(D2, 0u));
   EMIT(SECLOSE(D2, 1u));
   EMIT(HWACLOSE(S1));
}

static void
emit_panel_fill(struct thames_emitter *emitter,
                const struct thames_subgraph *subgraph,
                const struct thames_operation *operation)
{
   const struct thames_conv *conv = &operation->conv;

   thames_transfer_emit_trigger(emitter, subgraph, conv->panel.channel);

   if (conv->panel_slices > 1u) {
      thames_emit_tile_event_wait(emitter);
   } else {
      if (conv->tile.triggered)
         thames_conv_emit_tile_pulse(emitter, subgraph, operation);
      thames_transfer_emit_wait(emitter, subgraph, conv->panel.channel,
                                conv->panel.queued_behind);
   }
}

void
thames_compile_conv(struct thames_subgraph *subgraph,
                    struct thames_operation *operation,
                    struct thames_kernel_buffer *kernel)
{
   struct thames_conv *conv = &operation->conv;
   const struct thames_tensor *input;
   const struct thames_tensor *output;
   struct thames_emitter emitter = {0};
   struct conv_chunk chunks[CONV_CHUNK_KINDS] = {0};
   const unsigned slice_groups = conv->channel_groups / conv->panel_slices;

   input = thames_find_tensor(subgraph, operation->input_idx[0]);
   output = thames_find_tensor(subgraph, operation->output_idx);

   assert(input && output);
   assert(thames_tensor_is_host_edge(subgraph, input) == conv->input_is_nhwc);
   assert(!thames_tensor_is_host_edge(subgraph, output));

   emitter.buf = kernel;
   emitter.copy_cycle_offset = conv->copy_cycle_offset;

   if (conv->panel.transferred)
      thames_transfer_add_panel(subgraph, conv, conv->panel.range.size);

   if (conv->tile.transferred)
      transfer_tile(subgraph, operation, input);

   for (unsigned first_group = 0; first_group < conv->channel_groups; first_group += slice_groups) {
      const struct conv_slice slice = {
         .first_group = first_group,
         .groups = slice_groups,
      };

      thames_conv_build_configs(subgraph, operation, chunks, input, output, &slice);
      if (first_group == 0)
         operation->constants_slot = chunks[CONV_CHUNK_FULL].configs;

      if (conv->panel.transferred)
         emit_panel_fill(&emitter, subgraph, operation);

      emit_bases(&emitter, subgraph, operation, input, output, &slice);

      switch (conv->walk) {
      case CONV_WALK_POINTWISE:
         thames_conv_emit_pointwise(&emitter, subgraph, operation, chunks);
         break;
      case CONV_WALK_WINDOWED:
         thames_conv_emit_windowed(&emitter, subgraph, operation, chunks);
         break;
      case CONV_WALK_STRIDED:
         thames_conv_emit_strided(&emitter, operation, chunks, input, output);
         break;
      }
   }

   operation->constants_size = subgraph->constants_size - operation->constants_slot;
}
