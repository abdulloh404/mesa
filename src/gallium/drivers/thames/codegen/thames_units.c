/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "thames_units.h"

#define UNITS_REG_TILE_SOURCE D10
#define UNITS_REG_TILE_CURSOR D11
#define UNITS_REG_FILL_INDEX  A1
#define UNITS_REG_FILL_COUNT  A2

#define UNITS_TILE_UNROLL 8u

void
thames_units_load_config(struct thames_emitter *emitter, uint32_t offset)
{
   const uint32_t high_offset = offset + THAMES_UNITS_CONFIG_HALF;

   EMIT(VLD4D(D1, THAMES_UNITS_REG_CONFIGS_BASE, high_offset, THAMES_UNITS_REG_HALF_HIGH));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);
   EMIT(VLD4D(D1, THAMES_UNITS_REG_CONFIGS_BASE, offset, THAMES_UNITS_REG_HALF_LOW));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);
}

void
thames_units_start_mma_open(struct thames_emitter *emitter, uint32_t config_offset,
                            uint32_t operand_offset)
{
   EMIT(VLD4D(D1, THAMES_UNITS_REG_CONFIGS_BASE, operand_offset, THAMES_UNITS_REG_MMA_OFFSET));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);

   thames_units_load_config(emitter, config_offset);
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_MMA_CONFIG_HIGH));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_MMA_CONFIG_LOW));
   EMIT(HWAOPEN(C2, THAMES_UNITS_REG_MMA_CONFIG_CONTROL, THAMES_UNITS_REG_MMA_OFFSET, 0x0u, MMA0));
}

void
thames_units_open_mma(struct thames_emitter *emitter, uint32_t config_offset,
                      uint32_t operand_offset)
{
   thames_units_start_mma_open(emitter, config_offset, operand_offset);
   thames_emit_nop(emitter, THAMES_UNITS_DELAY_OPEN_FIRST);
   thames_emit_nop(emitter, THAMES_UNITS_DELAY_OPEN_SECOND);
}

void
thames_units_open_bias_table(struct thames_emitter *emitter, uint32_t offset)
{
   thames_units_load_config(emitter, offset);
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_BIAS_TEMPLATE_HIGH));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_BIAS_TEMPLATE_LOW));
   EMIT(SAOPEN(C2, THAMES_UNITS_REG_BIAS_TEMPLATE_CONTROL, 1u));
   thames_emit_nop(emitter, THAMES_UNITS_DELAY_SAOPEN);
}

void
thames_units_open_scale_table(struct thames_emitter *emitter, uint32_t offset)
{
   thames_units_load_config(emitter, offset);
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_SCALE_TEMPLATE_HIGH));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_SCALE_TEMPLATE_LOW));
   EMIT(SAOPEN(C2, THAMES_UNITS_REG_SCALE_TEMPLATE_CONTROL, 3u));
   thames_emit_nop(emitter, THAMES_UNITS_DELAY_SAOPEN);
}

void
thames_units_open_store(struct thames_emitter *emitter, uint32_t offset)
{
   thames_units_load_config(emitter, offset);
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_SA0_TEMPLATE_HIGH));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_SA0_TEMPLATE_LOW));
   EMIT(SAOPEN(C2, THAMES_UNITS_REG_SA0_TEMPLATE_CONTROL, 0u));
   thames_emit_nop(emitter, THAMES_UNITS_DELAY_SAOPEN);
}

void
thames_units_open_paced_store(struct thames_emitter *emitter, uint32_t offset)
{
   thames_units_load_config(emitter, offset);
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_SA0_TEMPLATE_HIGH));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_SA0_TEMPLATE_LOW));
   EMIT(SAOPEN(C2, THAMES_UNITS_REG_SA0_TEMPLATE_CONTROL, 0u));
   EMIT(SAOPEN(C2, THAMES_UNITS_REG_SA0_TEMPLATE_CONTROL, 2u));
   thames_emit_nop(emitter, THAMES_UNITS_DELAY_SAOPEN);
}

static void
emit_fill_tile_step(struct thames_emitter *emitter, unsigned vectors)
{
   if (vectors > 0u)
      EMIT(VMV(S2, SE0PP, VB0));
   if (vectors > 1u)
      EMIT(VMV(S2, SE0PP, VB1));
   if (vectors > 2u)
      EMIT(VMV(S2, SE0PP, VB2));
   if (vectors > 3u)
      EMIT(VMV(S2, SE0PP, VB3));
   if (vectors > 4u)
      EMIT(VMV(S2, SE0PP, VB4));
   if (vectors > 5u)
      EMIT(VMV(S2, SE0PP, VB5));
   if (vectors > 6u)
      EMIT(VMV(S2, SE0PP, VB6));
   if (vectors > 7u)
      EMIT(VMV(S2, SE0PP, VB7));

   if (vectors > 0u)
      EMIT(VST32B_SA(D2, VB0, UNITS_REG_TILE_CURSOR));
   if (vectors > 1u)
      EMIT(VST32B_SA(D2, VB1, UNITS_REG_TILE_CURSOR));
   if (vectors > 2u)
      EMIT(VST32B_SA(D2, VB2, UNITS_REG_TILE_CURSOR));
   if (vectors > 3u)
      EMIT(VST32B_SA(D2, VB3, UNITS_REG_TILE_CURSOR));
   if (vectors > 4u)
      EMIT(VST32B_SA(D2, VB4, UNITS_REG_TILE_CURSOR));
   if (vectors > 5u)
      EMIT(VST32B_SA(D2, VB5, UNITS_REG_TILE_CURSOR));
   if (vectors > 6u)
      EMIT(VST32B_SA(D2, VB6, UNITS_REG_TILE_CURSOR));
   if (vectors > 7u)
      EMIT(VST32B_SA(D2, VB7, UNITS_REG_TILE_CURSOR));
}

void
thames_units_fill_tile(struct thames_emitter *emitter, uint32_t tile_read_offset,
                       uint32_t tile_write_offset, unsigned vectors)
{
   const unsigned steps = vectors / UNITS_TILE_UNROLL;
   const unsigned rest = vectors % UNITS_TILE_UNROLL;
   unsigned loop;

   EMIT(ADDD_I(D1, THAMES_UNITS_REG_FILL_READ_BASE, 0x0u, UNITS_REG_TILE_SOURCE));
   EMIT(ADDD_I(D1, THAMES_UNITS_REG_FILL_TILE_BASE, 0x0u, UNITS_REG_TILE_CURSOR));

   EMIT(ADDD_I(D1, THAMES_REG_CONSTANTS_BASE, tile_read_offset, THAMES_UNITS_REG_CONFIGS_BASE));
   THAMES_UNITS_OPEN_SE0(0u, UNITS_REG_TILE_SOURCE);

   EMIT(ADDD_I(D1, THAMES_REG_CONSTANTS_BASE, tile_write_offset, THAMES_UNITS_REG_CONFIGS_BASE));
   thames_units_open_store(emitter, 0u);

   thames_emit_copy_cycle_start(emitter);

   if (steps) {
      EMIT(MVKU32(L1, steps, UNITS_REG_FILL_COUNT));
      EMIT(MVKU32(L1, 0x0u, UNITS_REG_FILL_INDEX));
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);

      loop = thames_emit_position(emitter);
      emit_fill_tile_step(emitter, UNITS_TILE_UNROLL);
      EMIT(ADDW_I(D1, UNITS_REG_FILL_INDEX, 0x1u, UNITS_REG_FILL_INDEX));
      EMIT(CMPGTW(L1, UNITS_REG_FILL_COUNT, UNITS_REG_FILL_INDEX, A0));
      thames_emit_loop_end(emitter, loop);
   }

   if (rest)
      emit_fill_tile_step(emitter, rest);

   thames_emit_copy_cycle_stop(emitter);

   EMIT(SECLOSE(D2, 0u));
   EMIT(SACLOSE(C2, 0u));
}
