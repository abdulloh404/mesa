/*
 * Copyright 2025 Schrödinger, Inc.
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "compiler/shader_enums.h"
#include "vulkan/vulkan_core.h"

struct nir_shader;
struct kk_shader;

struct kk_rt_stage {
   struct kk_shader *shader; /* Full kk_shader pointer (for driver use) */
   struct nir_shader *nir;   /* NIR shader (for compiler use) */
   mesa_shader_stage stage;
};

struct kk_rt_group {
   VkRayTracingShaderGroupTypeKHR type;
   uint32_t stage_count;
   struct kk_rt_stage stages[3]; /* Max: closest_hit + any_hit + intersection */
};
