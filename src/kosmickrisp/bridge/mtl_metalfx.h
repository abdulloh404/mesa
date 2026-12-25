/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 */

#ifndef MTL_METALFX_H
#define MTL_METALFX_H 1

#include "mtl_types.h"

#include <stdbool.h>
#include <stdint.h>

struct mtl_metalfx_cache;

struct mtl_metalfx_params {
   mtl_texture *color;
   mtl_texture *depth;
   mtl_texture *motion;
   mtl_texture *output;
   uint32_t content_width, content_height;
   uint32_t out_width, out_height;
   float jitter_x, jitter_y;
   float motion_scale_x, motion_scale_y;
   float pre_exposure;
   bool reset;
   bool depth_reversed;
};

/* Encodes a MetalFX temporal scale into cmd_buf. *cache holds keyed scalers
 * (never released during encode, destroyed on device teardown). Returns false
 * and encodes nothing if MetalFX can't take these textures. */
bool mtl_metalfx_temporal_encode(struct mtl_metalfx_cache **cache,
                                 mtl_device *device, mtl_compiler *compiler,
                                 mtl_command_buffer *cmd_buf, mtl_fence *fence,
                                 const struct mtl_metalfx_params *params,
                                 unsigned encode_number, bool verbose);

void mtl_metalfx_cache_destroy(struct mtl_metalfx_cache **cache);

#endif /* MTL_METALFX_H */
