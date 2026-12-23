/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "nir.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct kk_air_binary {
   void *data;
   size_t size;
};

/* Bump whenever the emitter's output for the same NIR changes: it is part of
 * the pipeline cache key (kk_physical_device_init_pipeline_cache), so cached
 * AIR blobs from an older emitter are not used. */
#define KK_AIR_EMITTER_VERSION 17

/* Size of the fallback reason buffers below. */
#define KK_AIR_WHY_SIZE 128

struct kk_air_options {
   uint64_t disabled_workarounds;

   /* Fragment render target component counts (same semantics as
    * nir_to_msl_options::rts_component_count). */
   uint8_t rts_component_count[MAX_DRAW_BUFFERS];
};

/* Check if the shader is supported by the AIR emitter (air_emit.c).
 * On false, why (KK_AIR_WHY_SIZE bytes) holds the fallback reason. */
bool kk_nir_is_air_supported(const nir_shader *nir,
                             const struct kk_air_options *options, char *why);

/* Compile a supported SSA NIR shader into an AIR 2.8 metallib binary image.
 * Returns true on success, filling in out_bin (caller frees out_bin->data with free()).
 * If unsupported or error, returns false with the reason in why
 * (KK_AIR_WHY_SIZE bytes). */
bool kk_nir_to_air(nir_shader *nir,
                   const char *entrypoint_name,
                   const struct kk_air_options *options,
                   struct kk_air_binary *out_bin, char *why);

/* Build a minimal empty compute AIR 2.8 metallib for the device-init
 * compatibility probe (mtl_new_library_with_data). Caller frees out_bin->data. */
bool kk_air_self_test_metallib(struct kk_air_binary *out_bin);
