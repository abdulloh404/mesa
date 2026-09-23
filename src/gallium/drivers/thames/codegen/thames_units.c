/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "thames_units.h"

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
