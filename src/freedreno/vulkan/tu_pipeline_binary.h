/*
 * Copyright © 2026 Google LLC
 * SPDX-License-Identifier: MIT
 */

#ifndef TU_PIPELINE_BINARY_H
#define TU_PIPELINE_BINARY_H

#include "tu_common.h"
#include "tu_pipeline.h"
#include "tu_shader.h"

/*
 * Magic identifiers prefixed to serialized pipeline binary payloads to
 * allow tu_create_pipeline_binary_from_data to safely distinguish between
 * compiled shader binaries (IR3 machine code) and pre-link NIR shaders.
 */
enum tu_pipeline_binary_magic {
   TU_PIPELINE_BINARY_MAGIC_SHADER = 0x54555342, /* "TUSB" - Turnip Shader Binary */
   TU_PIPELINE_BINARY_MAGIC_NIR    = 0x54554e42, /* "TUNB" - Turnip NIR Binary */
};

/*
 * 8-byte aligned header prefixed to serialized vk_pipeline_cache_object blobs
 * so that the trailing payload satisfies VK_PIPELINE_CACHE_BLOB_ALIGN (8 bytes)
 * and can be passed directly to vk_pipeline_cache_create_and_insert_object().
 */
struct tu_pipeline_binary_header {
   uint32_t magic;
   uint32_t reserved;
};
static_assert(sizeof(struct tu_pipeline_binary_header) == VK_PIPELINE_CACHE_BLOB_ALIGN,
              "tu_pipeline_binary_header must maintain 8-byte blob alignment");

/*
 * Internal representation of a VkPipelineBinaryKHR object. Holds the unique
 * lookup key, the serialized binary payload data, and flags indicating whether
 * it contains compiled shader code or NIR intermediate representation.
 */
struct tu_pipeline_binary {
   struct vk_object_base base;
   uint8_t key[BLAKE3_KEY_LEN];
   size_t key_size;
   size_t size;
   void *data;
   bool is_nir;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(tu_pipeline_binary, base,
                               VkPipelineBinaryKHR,
                               VK_OBJECT_TYPE_PIPELINE_BINARY_KHR)

/*
 * Deserializes precompiled pipeline binaries via vk_pipeline_cache, populating
 * both the in-memory object cache and on-disk shader cache when enabled.
 * NIR binaries are returned in *nir_shaders_out, or dropped if it is NULL.
 */
bool
tu_pipeline_binary_deserialize(struct vk_pipeline_cache *cache,
                               const VkPipelineBinaryInfoKHR *bin_info,
                               struct tu_shader *shaders[MESA_SHADER_STAGES],
                               struct tu_nir_shaders **nir_shaders_out);

#endif /* TU_PIPELINE_BINARY_H */
