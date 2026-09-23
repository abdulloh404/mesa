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
thames_units_open_store(struct thames_emitter *emitter, uint32_t offset)
{
   thames_units_load_config(emitter, offset);
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_SA0_TEMPLATE_HIGH));
   EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_SA0_TEMPLATE_LOW));
   EMIT(SAOPEN(C2, THAMES_UNITS_REG_SA0_TEMPLATE_CONTROL, 0u));
   thames_emit_nop(emitter, THAMES_UNITS_DELAY_SAOPEN);
}
