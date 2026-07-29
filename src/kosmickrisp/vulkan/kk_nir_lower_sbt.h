/*
 * Copyright 2025 Schrödinger, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef KK_NIR_LOWER_SBT_H
#define KK_NIR_LOWER_SBT_H

#include "kosmickrisp/compiler/nir_to_msl.h"

/**
 * Create the shader binding table info for KosmicKrisp's root descriptor table
 * layout.
 *
 * This helper computes the offsets based on the actual kk_root_descriptor_table
 * struct layout, keeping the backend-specific knowledge in the driver code.
 */
struct shader_binding_table_info kk_nir_lower_sbt_options_kk(void);

#endif /* KK_NIR_LOWER_SBT_H */
