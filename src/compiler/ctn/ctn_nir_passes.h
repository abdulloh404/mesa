/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "nir_defines.h"

#ifdef __cplusplus
extern "C" {
#endif

bool ctn_nir_fixup_deref_modes(nir_shader *shader);
bool ctn_nir_convert_derefs_to_32bit(nir_shader *shader);

void ctn_postprocess_nir(nir_shader *shader);

#ifdef __cplusplus
}
#endif
