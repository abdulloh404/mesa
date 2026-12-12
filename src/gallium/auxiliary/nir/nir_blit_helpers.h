/*
 * Copyright 2026 Collabora Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef NIR_BLIT_HELPERS_H
#define NIR_BLIT_HELPERS_H

#include "nir/nir_defines.h"

#include "pipe/p_defines.h"

#include "compiler/shader_enums.h"

struct pipe_context;

void *
nir_make_color_blit_frag_shader(struct pipe_context *pipe,
                                enum pipe_texture_target target,
                                nir_alu_type stype,
                                nir_alu_type dtype,
                                bool use_txf,
                                enum glsl_interp_mode interpolation);

void *
nir_create_layered_clear_shader(struct pipe_context *pipe);

#endif /* NIR_BLIT_HELPERS_H */
