/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "stddef.h"
#include "stdint.h"
#include "nir_defines.h"

#ifdef __cplusplus
extern "C" {
#endif

nir_shader *ctn_nir_from_binary(const uint8_t *binary_data, size_t binary_size, unsigned int default_workgroup_size[3],
                                void *constant_data, size_t constant_data_size);

#ifdef __cplusplus
}
#endif
