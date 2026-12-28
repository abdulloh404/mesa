/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <stdint.h>

#include "../thames_ml.h"
#include "thames_codegen.h"
#include "thames_dw_priv.h"
#include "thames_emit.h"
#include "thames_units.h"

#include "asm/assembler.h"

#define DW_REG_CHANNELS_REMAINING A14
#define DW_REG_BANK_CHANNELS      A11
#define DW_REG_PAIR_COUNT         A1
#define DW_REG_WEIGHT_ROW0        VBL0
#define DW_REG_WEIGHT_ROW1        VBL1
#define DW_REG_WEIGHT_ROW2        VBL2

#define DW_WINDOW_ROWS 3u

static void
dw_channel_columns(struct thames_emitter *emitter, enum dw_walk walk,
                   unsigned channels)
{
   EMIT(VLD32B(D1, DW_REG_SCALE_BASE, 0x0u, VB3));
   EMIT(VLD32B(D1, DW_REG_SHIFT_BASE, 0x0u, VB2));
   EMIT(VLD32B(D1, DW_REG_BIAS_BASE, 0x0u, VB0));
   thames_emit_nop(emitter, 3u);
   EMIT(VPERM(C2, VBM1, VB3, VBL0));
   EMIT(VPERM(C2, VBM1, VB2, VBL1));
   EMIT(VPERM(C2, VBM3, VB0, VBL2));
   if (walk == DW_WALK_WIDE)
      EMIT(VPERM(C2, VBM2, VB0, VBL3));
   thames_emit_nop(emitter, 1u);

   EMIT(HWAOPEN(L2, VBL0, VBL0, DW_HWAOPEN_SCALE, MMA0));
   if (walk == DW_WALK_NARROW)
      EMIT(VMVK32(S2, 0x0u, VBL3, 1u));
   EMIT(HWAOPEN(L2, VBL1, VBL1, DW_HWAOPEN_SHIFT, MMA0));
   {
      EMIT(HWAOPEN(L2, VBL3, VBL2, DW_HWAOPEN_BIAS_LOW, MMA0, 1u));
      EMIT(CMPEQW_I(L1, DW_REG_FIRST_RUN, 0x0u, A0, 0u));
   }
   {
      EMIT(HWAOPEN(C2, THAMES_UNITS_REG_MMA_CONFIG_CONTROL,
                   THAMES_UNITS_REG_HALF_HIGH, 0x0u, MMA0, 1u));
      EMIT(ADDD_I(D1, DW_REG_BIAS_BASE, 4u * channels,
                  DW_REG_BIAS_BASE, 1u));
      EMIT(ADDD_I(D2, DW_REG_SCALE_BASE, channels,
                  DW_REG_SCALE_BASE, 1u));
      EMIT(ADDD_I(L1, DW_REG_SHIFT_BASE, channels,
                  DW_REG_SHIFT_BASE, 1u));
      EMIT(B_P(PRED_NOT(A0), B1, 0, 0u));
   }
}

static void
emit_narrow_pairs(struct thames_emitter *emitter, const struct dw_chunk *chunk)
{
   unsigned loop;

   EMIT(ADDW_I(D1, DW_REG_BANK_CHANNELS, 0x1u, AL1));
   EMIT(SHRW_I(L1, AL1, 0x1u, DW_REG_PAIR_COUNT));

   loop = thames_emit_position(emitter);
   thames_dw_emit_run_store_base(emitter);
   dw_channel_columns(emitter, DW_WALK_NARROW, 2u);
   thames_dw_emit_body(emitter, chunk);
   thames_dw_emit_group_backedge(emitter);
   EMIT(ADDW_I(D1, DW_REG_PAIR_COUNT, -1, DW_REG_PAIR_COUNT));
   EMIT(B_P(PRED(DW_REG_PAIR_COUNT), B1, thames_calc_branch_offset(emitter, thames_emit_position(emitter), loop)));
   thames_emit_delay_slots(emitter);
}

static void
emit_narrow_weight_loads(struct thames_emitter *emitter)
{
   EMIT(VLD32B_SA2_PI(D1, DW_REG_WEIGHT_PANEL, 2, DW_REG_WEIGHT_ROW0));
   EMIT(VLD32B_SA2_PI(D1, DW_REG_WEIGHT_PANEL, 2, DW_REG_WEIGHT_ROW1));
   EMIT(VLD32B_SA2_PI(D1, DW_REG_WEIGHT_PANEL, 2, DW_REG_WEIGHT_ROW2));
}

static void
emit_narrow_weight_pushes(struct thames_emitter *emitter)
{
   EMIT(HWALDA(L2, DW_REG_WEIGHT_ROW0));
   EMIT(HWALDA(L2, DW_REG_WEIGHT_ROW1));
   EMIT(HWALDA(L2, DW_REG_WEIGHT_ROW2));
}

static void
emit_narrow_weight_bank(struct thames_emitter *emitter, bool single_channel_bank)
{
   const unsigned loop_words = 2u * DW_WINDOW_ROWS + 3u;
   unsigned skip = 0;
   unsigned loop;

   EMIT(UNPROT(0x1u));
   EMIT(ADDW_I(D1, DW_REG_BANK_CHANNELS, -1, A0));
   emit_narrow_weight_loads(emitter);
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD + 1u - DW_WINDOW_ROWS);
   if (single_channel_bank) {
      skip = thames_emit_position(emitter);
      EMIT(B_P(PRED_NOT(A0), B1, 0, 0u));
      thames_emit_delay_slots(emitter);
   }

   thames_emit_keep_span_in_fetch_packet(emitter, 0u, loop_words);
   loop = thames_emit_position(emitter);
   {
      EMIT(HWALDA(L2, DW_REG_WEIGHT_ROW0, 1u));
      EMIT(VLD32B_SA2_PI(D1, DW_REG_WEIGHT_PANEL, 2, DW_REG_WEIGHT_ROW0));
   }
   {
      EMIT(HWALDA(L2, DW_REG_WEIGHT_ROW1, 1u));
      EMIT(VLD32B_SA2_PI(D1, DW_REG_WEIGHT_PANEL, 2, DW_REG_WEIGHT_ROW1));
   }
   {
      EMIT(HWALDA(L2, DW_REG_WEIGHT_ROW2, 1u));
      EMIT(VLD32B_SA2_PI(D1, DW_REG_WEIGHT_PANEL, 2, DW_REG_WEIGHT_ROW2));
   }
   EMIT(ADDW_I(D1, A0, -1, A0));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD - DW_WINDOW_ROWS - 1u);
   EMIT(B_P(PRED(A0), B1, 0, 0u));
   thames_emit_patch_branch(emitter, thames_emit_position(emitter) - 1, loop);
   assert(thames_emit_position(emitter) - loop == loop_words);

   if (single_channel_bank)
      thames_emit_patch_branch(emitter, skip, thames_emit_position(emitter));
   emit_narrow_weight_pushes(emitter);
   EMIT(PROT());
}

static void
emit_narrow_banks(struct thames_emitter *emitter, const struct thames_operation *operation,
                  const struct dw_chunk *chunk)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned bank_channels = ((64u / conv->window.height) + 0x1fu) & 0x1eu;
   unsigned loop;

   EMIT(MVKU32(L1, conv->chunk_channels, DW_REG_CHANNELS_REMAINING));
   EMIT(MVKU32(L1, bank_channels, DW_REG_BANK_CHANNELS));
   loop = thames_emit_position(emitter);
   EMIT(CMPGEW(L1, DW_REG_CHANNELS_REMAINING, DW_REG_BANK_CHANNELS,
               A0));
   EMIT(MV_P(PRED_NOT(A0), D1, DW_REG_CHANNELS_REMAINING,
             DW_REG_BANK_CHANNELS));
   EMIT(SUBW(S1, DW_REG_CHANNELS_REMAINING, DW_REG_BANK_CHANNELS,
             DW_REG_CHANNELS_REMAINING));

   thames_dw_emit_group_setup(emitter);
   emit_narrow_weight_bank(emitter, conv->chunk_channels % bank_channels == 1u);
   emit_narrow_pairs(emitter, chunk);

   EMIT(SACLOSE(C2, 0x3u));
   EMIT(CMPGTW_I(L1, DW_REG_CHANNELS_REMAINING, 0x0u, A0));
   thames_emit_loop_end(emitter, loop);
}

static void
emit_narrow_chunk(struct thames_emitter *emitter, const struct thames_operation *operation,
                  const struct dw_chunk *chunk)
{
   thames_units_fill_tile(emitter, chunk->tile_read, chunk->tile_write, chunk->tile_vectors);
   thames_dw_open_units(emitter, chunk);

   EMIT(VLD32B(D1, THAMES_UNITS_REG_CONFIGS_BASE,
               DW_CONFIGS_OFFSET(scale_shift_narrow), VBM1));
   EMIT(VLD32B(D1, THAMES_UNITS_REG_CONFIGS_BASE,
               DW_CONFIGS_OFFSET(bias_narrow), VBM3));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);

   emit_narrow_banks(emitter, operation, chunk);
}

void
thames_dw_emit_narrow(struct thames_emitter *emitter,
                      const struct thames_subgraph *subgraph,
                      const struct thames_operation *operation,
                      const struct dw_chunk *chunk,
                      const struct thames_tensor *input,
                      const struct thames_tensor *output)
{
   unsigned loop;

   thames_dw_emit_bases(emitter, subgraph, operation, input, output);

   EMIT(MVKU32(L1, 0x0u, DW_REG_CHUNK_INDEX));
   loop = thames_emit_position(emitter);
   emit_narrow_chunk(emitter, operation, chunk);
   if (dw_calc_num_chunks(operation) > 1u)
      thames_dw_emit_chunk_advance(emitter, operation, loop);

   thames_dw_emit_closes(emitter);
}

static void
emit_wide_run(struct thames_emitter *emitter, const struct dw_chunk *chunk)
{
   thames_dw_emit_run_store_base(emitter);
   thames_dw_emit_group_setup(emitter);
   thames_dw_load_weight_bank(emitter, chunk, 1u);
   dw_channel_columns(emitter, DW_WALK_WIDE, 1u);
   thames_dw_emit_body(emitter, chunk);
   thames_dw_emit_group_backedge(emitter);
   EMIT(SACLOSE(C2, 0x3u));
}

static void
emit_wide_chunk(struct thames_emitter *emitter, const struct thames_operation *operation,
                const struct dw_chunk *chunk)
{
   unsigned run;

   thames_units_fill_tile(emitter, chunk->tile_read, chunk->tile_write, chunk->tile_vectors);
   thames_dw_open_units(emitter, chunk);

   for (run = 0; run < operation->conv.chunk_channels; run++)
      emit_wide_run(emitter, chunk);
}

void
thames_dw_emit_wide(struct thames_emitter *emitter,
                    const struct thames_subgraph *subgraph,
                    const struct thames_operation *operation,
                    const struct dw_chunk *chunk,
                    const struct thames_tensor *input,
                    const struct thames_tensor *output)
{
   unsigned loop;

   thames_dw_emit_bases(emitter, subgraph, operation, input, output);

   EMIT(MVKU32(L1, 0x0u, DW_REG_CHUNK_INDEX));
   loop = thames_emit_position(emitter);
   emit_wide_chunk(emitter, operation, chunk);
   if (dw_calc_num_chunks(operation) > 1u)
      thames_dw_emit_chunk_advance(emitter, operation, loop);

   thames_dw_emit_closes(emitter);
}
