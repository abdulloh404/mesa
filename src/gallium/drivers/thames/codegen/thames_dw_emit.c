/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <stddef.h>

#include "util/macros.h"

#include "../thames_l2.h"
#include "../thames_ml.h"
#include "../thames_transfer.h"
#include "thames_codegen.h"
#include "thames_dw_priv.h"
#include "thames_emit.h"
#include "thames_kernel_buffer.h"
#include "thames_units.h"

#include "asm/assembler.h"

static void
dw_set_loop_branch(struct thames_emitter *emitter, unsigned loop)
{
   thames_emit_patch_branch(emitter, thames_emit_position(emitter) - 1, loop);
}

static unsigned
dw_steady_words(const struct dw_chunk *chunk)
{
   if (chunk->decimate)
      return DW_STEADY_WORDS_DECIMATE;

   return DW_STEADY_WORDS;
}

static unsigned
dw_warm_basis(const struct dw_chunk *chunk)
{
   return 2u * chunk->window_height - 1u;
}

static void
dw_emit_b_clear(struct thames_emitter *emitter, const struct dw_chunk *chunk)
{
   uint32_t pad;
   unsigned loop;

   if (chunk->taps >= DW_MMA_SIZE)
      return;

   EMIT(UNPROT(0x1u));

   pad = chunk->fill;
   pad |= pad << 8;
   pad |= pad << 16;
   EMIT(VMVK32(L2, pad, DW_REG_WEIGHT));

   EMIT(MVKU32(L1, DW_MMA_SIZE - chunk->taps - 1u, DW_REG_LOOP_COUNT));
   thames_emit_keep_span_in_fetch_packet(emitter, 0u, 4u);
   loop = thames_emit_position(emitter);
   {
      EMIT(ADDW_I_P(PRED(DW_REG_LOOP_COUNT), D1, DW_REG_LOOP_COUNT, (-1), DW_REG_LOOP_COUNT, 1u));
      EMIT(HWALDB(L2, DW_REG_WEIGHT, 0u));
   }
   {
      EMIT(HWALDB(L2, DW_REG_WEIGHT, 1u));
      EMIT(B_P(PRED(DW_REG_LOOP_COUNT), B1, 0, 0u));
   }
   dw_set_loop_branch(emitter, loop);

   EMIT(PROTCLR());
}

static void
dw_emit_a_clear(struct thames_emitter *emitter)
{
   unsigned loop;

   EMIT(UNPROT(0x1u));
   EMIT(VMVK32(L2, 0u, DW_REG_WEIGHT));
   EMIT(MVKU32(L1, DW_A_CLEAR_ROWS - 1u, DW_REG_LOOP_COUNT));
   thames_emit_keep_span_in_fetch_packet(emitter, 0u, 3u);
   loop = thames_emit_position(emitter);
   {
      EMIT(HWALDA(L2, DW_REG_WEIGHT, 1u));
      EMIT(ADDW_I_P(PRED(DW_REG_LOOP_COUNT), D1, DW_REG_LOOP_COUNT, (-1), DW_REG_LOOP_COUNT, 1u));
      EMIT(B_P(PRED(DW_REG_LOOP_COUNT), B1, 0, 0u));
   }
   dw_set_loop_branch(emitter, loop);
}

void
thames_dw_emit_group_setup(struct thames_emitter *emitter)
{
   EMIT(HWAOPEN(C2, THAMES_UNITS_REG_MMA_CONFIG_CONTROL,
                THAMES_UNITS_REG_HALF_HIGH, 0x0u, MMA0));
   EMIT(SAOPEN(C2, THAMES_UNITS_REG_SCALE_TEMPLATE_CONTROL, 3u));
}

void
thames_dw_emit_run_store_base(struct thames_emitter *emitter)
{
   EMIT(ADDD_I(D1, DW_REG_STORE_BASE, 0x0u, DW_REG_RUN_STORE_BASE));
   EMIT(MV(D1, DW_REG_RUN_STORE_BASE, DW_REG_STORE_CURSOR));
   EMIT(MV(D1, DW_REG_RUN_STORE_BASE, DW_REG_DRAIN_STORE_BASE));
}

void
thames_dw_load_weight_bank(struct thames_emitter *emitter, const struct dw_chunk *chunk,
                           unsigned channels)
{
   const unsigned pushes = channels * chunk->window_height;
   unsigned i;

   EMIT(UNPROT(0x1u));
   for (i = 0; i < pushes; i++) {
      EMIT(VLD32B_SA2_PI(D1, DW_REG_WEIGHT_PANEL, 2, DW_REG_WEIGHT));
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);
      EMIT(HWALDA(L2, DW_REG_WEIGHT));
   }
   EMIT(PROT());
}

void
thames_dw_open_units(struct thames_emitter *emitter, const struct dw_chunk *chunk)
{
   EMIT(ADDD_I(D1, THAMES_REG_CONSTANTS_BASE, chunk->configs,
               THAMES_UNITS_REG_CONFIGS_BASE));
   EMIT(ADDD_I(D1, DW_REG_TILE_BASE, chunk->activations_offset, DW_REG_ACTIVATIONS_CURSOR));

   thames_units_start_mma_open(emitter, DW_CONFIGS_OFFSET(mma_config), DW_CONFIGS_OFFSET(mma_offset));
   dw_emit_b_clear(emitter, chunk);
   thames_units_start_mma_open(emitter, DW_CONFIGS_OFFSET(mma_config_bank_preload),
                               DW_CONFIGS_OFFSET(mma_offset));
   dw_emit_a_clear(emitter);
   thames_emit_nop(emitter, THAMES_UNITS_DELAY_OPEN_FIRST);
   thames_emit_nop(emitter, THAMES_UNITS_DELAY_OPEN_SECOND);

   if (chunk->fill) {
      EMIT(MVKU32(L2, chunk->fill, B0));
      EMIT(MVC(S1X, B0, THAMES_UNITS_REG_SE0_FILL));
      EMIT(MVC(S1X, B0, THAMES_UNITS_REG_SE1_FILL));
   }
   THAMES_UNITS_OPEN_SE0(DW_CONFIGS_OFFSET(weights_template), DW_REG_ACTIVATIONS_CURSOR);
   EMIT(ADDD_I(D1, DW_REG_ACTIVATIONS_CURSOR, 0x20u, DW_REG_ACTIVATIONS_CURSOR));
   THAMES_UNITS_OPEN_SE1(DW_CONFIGS_OFFSET(activations_template), DW_REG_ACTIVATIONS_CURSOR);

   thames_units_open_store(emitter, DW_CONFIGS_OFFSET(store_template));
   EMIT(SAOPEN(C2, THAMES_UNITS_REG_SA0_TEMPLATE_CONTROL, 1u));

   thames_units_load_config(emitter, DW_CONFIGS_OFFSET(counter_template));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_SA0_TEMPLATE_HIGH));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_SA0_TEMPLATE_LOW));
   EMIT(SAOPEN(C2, THAMES_UNITS_REG_SA0_TEMPLATE_CONTROL, 2u));

   thames_units_load_config(emitter, DW_CONFIGS_OFFSET(mma_config_steady));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_MMA_CONFIG_HIGH));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_MMA_CONFIG_LOW));

   thames_units_load_config(emitter, DW_CONFIGS_OFFSET(scale_table_template));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_SCALE_TEMPLATE_HIGH));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_SCALE_TEMPLATE_LOW));

   EMIT(VLD4D(D1, THAMES_UNITS_REG_CONFIGS_BASE,
              DW_CONFIGS_OFFSET(mma_offset),
              THAMES_UNITS_REG_HALF_HIGH));
   EMIT(VLD4D(D1, THAMES_UNITS_REG_CONFIGS_BASE,
              DW_CONFIGS_OFFSET(broadcast_low), VBM1));
   EMIT(VLD4D(D1, THAMES_UNITS_REG_CONFIGS_BASE,
              DW_CONFIGS_OFFSET(broadcast_low), VBM2));
   EMIT(VLD4D(D1, THAMES_UNITS_REG_CONFIGS_BASE,
              DW_CONFIGS_OFFSET(bias_word), VBM3));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);

   if (chunk->decimate) {
      EMIT(VLD32B(D1, THAMES_REG_CONSTANTS_BASE,
                  chunk->column_select, DW_REG_COLUMN_SELECT));
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);
   }
}

static void
emit_dw_ramp(struct thames_emitter *emitter, const struct dw_chunk *chunk)
{
   const unsigned preload = dw_warm_basis(chunk) - 2u;
   const unsigned lag = dw_store_lag(chunk);
   ASSERTED unsigned ramp_start;
   unsigned loop;
   unsigned i;
   unsigned ramp_span;

   EMIT(MVKU32(L1, preload, DW_REG_LOOP_COUNT));
   thames_emit_keep_span_in_fetch_packet(emitter, 0u, 6u);
   loop = thames_emit_position(emitter);
   {
      EMIT(HWALDBC_SE(L2, 1u));
      EMIT(ADDW_I_P(PRED(DW_REG_LOOP_COUNT), D1, DW_REG_LOOP_COUNT, (-1), DW_REG_LOOP_COUNT, 1u));
      EMIT(NOP(0x1u, 1u));
      EMIT(NOP(0x1u, 1u));
      EMIT(NOP(0x1u, 1u));
      EMIT(B_P(PRED(DW_REG_LOOP_COUNT), B1, 0, 0u));
   }
   dw_set_loop_branch(emitter, loop);
   EMIT(HWALDBC_SE(L2));

   EMIT(MVKU32(L1, chunk->stores - DW_STORES_IN_FLIGHT - 1u - lag, DW_REG_LOOP_COUNT));

   ramp_span = DW_WARMUP_WORDS + DW_RAMP_WORDS + lag * 4u;

   thames_emit_keep_span_in_fetch_packet(emitter, ramp_span, dw_steady_words(chunk));
   ramp_start = thames_emit_position(emitter);

   for (i = 0; i < DW_WARMUP_OPERATES; i++) {
      EMIT(HWAOP(S1, SA3ADV, 1u));
      EMIT(HWALDBC_SE(L2, 0u));
   }
   for (i = 0; i < DW_RAMP_TRANSFERS; i++) {
      EMIT(HWAOPXFERB(S1, SA3ADV, PSA1ADV, 1u));
      EMIT(HWALDBC_SE(L2, 0u));
   }
   for (i = 0; i < DW_RAMP_RECEIVES; i++) {
      EMIT(HWARCVS(S2, 0x0, MMA0, DW_REG_RESULT, 1u));
      EMIT(HWAOPXFERB(S1, SA3ADV, PSA1ADV, 1u));
      EMIT(HWALDBC_SE(L2, 0u));
   }
   for (i = 0; i < lag; i++) {
      EMIT(HWARCVS(S2, 0x0, MMA0, DW_REG_RESULT, 1u));
      EMIT(VPERM(C2, DW_REG_COLUMN_SELECT, DW_REG_RESULT, DW_REG_STORE_ROW, 1u));
      EMIT(HWAOPXFERB(S1, SA3ADV, PSA1ADV, 1u));
      EMIT(HWALDBC_SE(L2, 0u));
   }

   assert((thames_emit_position(emitter) - ramp_start) == ramp_span);
}

static void
emit_dw_steady(struct thames_emitter *emitter, const struct dw_chunk *chunk)
{
   unsigned loop = thames_emit_position(emitter);
   const unsigned steady_words = dw_steady_words(chunk);

   assert(thames_emit_span_fits_fetch_packet(emitter, 0u, steady_words));

   if (chunk->decimate) {
      EMIT(VST32B_SA(D2, DW_REG_STORE_ROW, DW_REG_STORE_CURSOR, 1u));
      EMIT(ADDW_I_P(PRED(DW_REG_LOOP_COUNT), D1, DW_REG_LOOP_COUNT, (-1), DW_REG_LOOP_COUNT, 1u));
      EMIT(HWARCVS(S2, 0x0, MMA0, DW_REG_RESULT, 1u));
      EMIT(VPERM(C2, DW_REG_COLUMN_SELECT, DW_REG_RESULT, DW_REG_STORE_ROW, 1u));
      EMIT(HWAOPXFERB(S1, SA3ADV, PSA1ADV, 1u));
      EMIT(HWALDBC_SE(L2, 1u));
      EMIT(B_P(PRED(DW_REG_LOOP_COUNT), B1, 0, 0u));
   } else {
      EMIT(VST32B_SA(D2, DW_REG_RESULT, DW_REG_STORE_CURSOR, 1u));
      EMIT(ADDW_I_P(PRED(DW_REG_LOOP_COUNT), D1, DW_REG_LOOP_COUNT, (-1), DW_REG_LOOP_COUNT, 1u));
      EMIT(HWARCVS(S2, 0x0, MMA0, DW_REG_RESULT, 1u));
      EMIT(HWAOPXFERB(S1, SA3ADV, PSA1ADV, 1u));
      EMIT(HWALDBC_SE(L2, 1u));
      EMIT(B_P(PRED(DW_REG_LOOP_COUNT), B1, 0, 0u));
   }
   dw_set_loop_branch(emitter, loop);

   assert((thames_emit_position(emitter) - loop) == steady_words);
}

static void
emit_dw_drain_decimate(struct thames_emitter *emitter, const struct dw_chunk *chunk)
{
   const unsigned recv = DW_STORES_IN_FLIGHT - DW_DRAIN_CMAT;
   const unsigned close_stores = DW_DRAIN_CLOSE_STORES + dw_store_lag(chunk);
   unsigned i;

   for (i = 0; i < DW_DRAIN_CMAT; i++) {
      EMIT(HWAXFERB(L1, CMAT, 1u, 1u, 1u));
      EMIT(VST32B_SA(D2, DW_REG_STORE_ROW, DW_REG_STORE_CURSOR, 1u));
      EMIT(VPERM(C2, DW_REG_COLUMN_SELECT, DW_REG_RESULT, DW_REG_STORE_ROW, 1u));
      EMIT(HWARCVS(S2, 0x0, MMA0, DW_REG_RESULT, 0u));
   }
   for (i = 0; i < recv; i++) {
      EMIT(VST32B_SA(D2, DW_REG_STORE_ROW, DW_REG_STORE_CURSOR, 1u));
      EMIT(VPERM(C2, DW_REG_COLUMN_SELECT, DW_REG_RESULT, DW_REG_STORE_ROW, 1u));
      EMIT(HWARCVS(S2, 0x0, MMA0, DW_REG_RESULT, 0u));
   }
   for (i = 0; i < DW_DRAIN_CLOSE_STORES; i++) {
      EMIT(VST32B_SA(D2, DW_REG_STORE_ROW, DW_REG_STORE_CURSOR, 1u));
      EMIT(VPERM(C2, DW_REG_COLUMN_SELECT, DW_REG_RESULT, DW_REG_STORE_ROW, 0u));
   }
   for (i = DW_DRAIN_CLOSE_STORES; i < close_stores; i++)
      EMIT(VST32B_SA(D2, DW_REG_STORE_ROW, DW_REG_STORE_CURSOR, 0u));
   thames_emit_nop(emitter, 2u);
}

static void
emit_dw_drain(struct thames_emitter *emitter)
{
   unsigned i;

   for (i = 0; i < DW_DRAIN_CMAT; i++) {
      EMIT(HWAXFERB(L1, CMAT, 1u, 1u, 1u));
      EMIT(VST32B_SA(D2, DW_REG_RESULT, DW_REG_STORE_CURSOR, 1u));
      EMIT(HWARCVS(S2, 0x0, MMA0, DW_REG_RESULT, 0u));
   }
   for (i = 0; i < DW_DRAIN_STORE_RECV; i++) {
      EMIT(VST32B_SA(D2, DW_REG_RESULT, DW_REG_STORE_CURSOR, 1u));
      EMIT(HWARCVS(S2, 0x0, MMA0, DW_REG_RESULT, 0u));
   }
   {
      EMIT(HWARCVS(S2, 0x0, MMA0, VB8, 1u));
      EMIT(VST32B_SA(D2, DW_REG_RESULT, DW_REG_STORE_CURSOR, 0u));
   }
   {
      EMIT(HWARCVS(S2, 0x0, MMA0, VB7, 1u));
      EMIT(VST32B_SA(D2, DW_REG_RESULT, DW_REG_STORE_CURSOR, 0u));
   }
   {
      EMIT(HWARCVS(S2, 0x0, MMA0, VB6, 1u));
      EMIT(VST32B_SA(D2, DW_REG_RESULT, DW_REG_STORE_CURSOR, 0u));
   }
   {
      EMIT(HWARCVS(S2, 0x0, MMA0, DW_REG_RESULT, 1u));
      EMIT(VST32B_SA(D2, DW_REG_RESULT, DW_REG_STORE_CURSOR, 0u));
   }
   EMIT(VST32B_SA(D2, VB8, DW_REG_DRAIN_STORE_BASE, 0u));
   EMIT(VST32B_SA(D2, VB7, DW_REG_DRAIN_STORE_BASE, 0u));
   EMIT(VST32B_SA(D2, VB6, DW_REG_DRAIN_STORE_BASE, 0u));
   EMIT(VST32B_SA(D2, DW_REG_RESULT, DW_REG_DRAIN_STORE_BASE, 0u));
}

void
thames_dw_emit_body(struct thames_emitter *emitter, const struct dw_chunk *chunk)
{
   EMIT(UNPROT(0x1u));
   emit_dw_ramp(emitter, chunk);
   emit_dw_steady(emitter, chunk);
   if (chunk->decimate)
      emit_dw_drain_decimate(emitter, chunk);
   else
      emit_dw_drain(emitter);
   EMIT(PROT());
}

void
thames_dw_emit_group_backedge(struct thames_emitter *emitter)
{
   EMIT(SABRK_M2(M2, 3u, 3u));
   EMIT(SABRK_M2(M2, 4u, 0u));
   EMIT(SABRK_M2(M2, 4u, 1u));
}

void
thames_dw_emit_bases(struct thames_emitter *emitter,
                     const struct thames_subgraph *subgraph,
                     const struct thames_operation *operation,
                     const struct thames_tensor *input,
                     const struct thames_tensor *output)
{
   const struct thames_address_range tile_data = thames_conv_get_tile_data(&operation->conv);
   const unsigned scale_gap = operation->conv.coefs.scale_offset - operation->conv.coefs.weights_offset;
   const unsigned bias_gap = operation->conv.coefs.bias_offset - operation->conv.coefs.weights_offset;
   const unsigned shift_gap = operation->conv.coefs.shift_offset - operation->conv.coefs.weights_offset;

   THAMES_EMIT_ADDRESS_RANGE_BASE(DW_REG_READ_BASE, &input->address_range);
   THAMES_EMIT_ADDRESS_RANGE_BASE(DW_REG_STORE_BASE, &output->address_range);
   THAMES_EMIT_ADDRESS_RANGE_BASE(DW_REG_WEIGHT_PANEL, &operation->conv.panel.range);
   THAMES_EMIT_ADDRESS_RANGE_BASE(DW_REG_TILE_BASE, &tile_data);

   EMIT(ADDD_I(D1, DW_REG_WEIGHT_PANEL, scale_gap, DW_REG_SCALE_BASE));
   EMIT(ADDD_I(D1, DW_REG_WEIGHT_PANEL, bias_gap, DW_REG_BIAS_BASE));
   EMIT(ADDD_I(D1, DW_REG_WEIGHT_PANEL, shift_gap, DW_REG_SHIFT_BASE));

   EMIT(MVKU32(L1, 0x0u, DW_REG_FIRST_RUN));
}

void
thames_dw_emit_chunk_advance(struct thames_emitter *emitter,
                             const struct thames_operation *operation, unsigned loop)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned plane = operation->ifm.height * operation->ifm.width;
   const unsigned channel_pitch = thames_calc_channel_pitch(plane);
   const unsigned panel_size = dw_calc_channel_panel_size(operation);
   const int weight_step = (int)(conv->chunk_channels * panel_size);
   const int read_step = (int)(conv->chunk_channels * channel_pitch);
   const int store_step = (int)(conv->chunk_channels * conv->output_plane_pitch);

   EMIT(ADDW_I(D1, DW_REG_CHUNK_INDEX, 0x1u, DW_REG_CHUNK_INDEX));
   EMIT(ADDD_I(D1, DW_REG_WEIGHT_PANEL, weight_step,
               DW_REG_WEIGHT_PANEL));
   EMIT(ADDD_I(D1, DW_REG_READ_BASE, read_step, DW_REG_READ_BASE));
   EMIT(ADDD_I(D1, DW_REG_STORE_BASE, store_step,
               DW_REG_STORE_BASE));
   EMIT(MVKU32(L1, dw_calc_num_chunks(operation), DW_REG_CHUNK_COUNT));
   EMIT(CMPGTW(L1, DW_REG_CHUNK_COUNT, DW_REG_CHUNK_INDEX, A0));
   thames_emit_loop_end(emitter, loop);
}

void
thames_dw_emit_closes(struct thames_emitter *emitter)
{
   EMIT(SECLOSE(D2, 0u));
   EMIT(SECLOSE(D2, 1u));
   EMIT(SACLOSE(C2, 0u));
   EMIT(SACLOSE(C2, 0x1u));
   EMIT(SACLOSE(C2, 0x2u));
   EMIT(HWACLOSE(S1));
}

void
thames_compile_dw(struct thames_subgraph *subgraph,
                  struct thames_operation *operation,
                  struct thames_kernel_buffer *kernel)
{
   const struct thames_tensor *input;
   const struct thames_tensor *output;
   struct thames_emitter emitter = {0};
   struct dw_chunk chunk = {0};

   input = thames_find_tensor(subgraph, operation->input_idx[0]);
   output = thames_find_tensor(subgraph, operation->output_idx);

   assert(input && output);
   assert(!thames_tensor_is_host_edge(subgraph, input));
   assert(!thames_tensor_is_host_edge(subgraph, output));

   thames_dw_build_configs(subgraph, operation, &chunk, input);
   operation->constants_slot = chunk.configs;
   operation->constants_size = subgraph->constants_size - operation->constants_slot;

   emitter.buf = kernel;
   emitter.copy_cycle_offset = operation->conv.copy_cycle_offset;

   if (operation->conv.panel.transferred) {
      thames_transfer_add_panel(subgraph, &operation->conv, operation->conv.coefs_size);
      thames_transfer_emit_trigger(&emitter, subgraph,
                                   operation->conv.panel.channel);
      thames_transfer_emit_wait(&emitter, subgraph, operation->conv.panel.channel,
                                operation->conv.panel.queued_behind);
   }

   switch (dw_choose_walk(operation)) {
   case DW_WALK_NARROW:
      thames_dw_emit_narrow(&emitter, subgraph, operation, &chunk, input,
                            output);
      break;
   case DW_WALK_WIDE:
      thames_dw_emit_wide(&emitter, subgraph, operation, &chunk, input,
                          output);
      break;
   }
}
