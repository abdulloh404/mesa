/*
 * Copyright 2026 Matt Turner
 * SPDX-License-Identifier: MIT
 */

#ifndef R600_NIR_AALINE_H
#define R600_NIR_AALINE_H

#include "nir.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Varyings that carry the line coordinates and the stipple counter from
 * the antialiased line GS to the fragment shader. */
#define R600_AALINE_COORD_SLOT VARYING_SLOT_VAR31
#define R600_AALINE_STIPPLE_SLOT VARYING_SLOT_VAR30

/* Whether the antialiased line GS can pass on all of these outputs of the
 * previous stage. */
bool
r600_aaline_gs_supports_outputs(uint64_t outputs_written);

/* The GS reads the viewport scale and the line width from
 * R600_BUFFER_INFO_CONST_BUFFER at byte offset R600_UCP_SIZE, after the
 * user clip planes. */
nir_shader *
r600_create_aaline_gs(const nir_shader_compiler_options *options,
                      uint64_t outputs_written);

/* factor is the stipple repeat factor, 1 to 256. */
bool
r600_lower_aaline_fs(nir_shader *sh, bool stipple, unsigned pattern,
                     unsigned factor);

#ifdef __cplusplus
}
#endif

#endif
