/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef GAMMA_SHADER_INTERFACE_H
#define GAMMA_SHADER_INTERFACE_H

#ifdef VULKAN
#else
#include "gamma_util.h"
#define mat4 gamma_mat4
#define vec3 gamma_vec3
#endif

struct gamma_render_params {
   mat4 transform;
   vec3 color;
};

struct gamma_push_constants {
   mat4 transform;
   uint32_t first_param;
   uint32_t flags;
};

#define GAMMA_RENDERER_COLOR_PUSH_CONSTANT   0
#define GAMMA_RENDERER_COLOR_PRIMITIVE_INDEX 1
#define GAMMA_RENDERER_COLOR_GEOMETRY_INDEX  2
#define GAMMA_RENDERER_COLOR_BIT_COUNT       2

#define GAMMA_RENDERER_FLAG_COLOR_MASK ((1u << GAMMA_RENDERER_COLOR_BIT_COUNT) - 1)

struct gamma_trace_ray_shader_info {
   uint64_t accel_struct;
   vec3 origin;
   float tmin;
   vec3 direction;
   float tmax;
   uint32_t flags_cull_mask;
   float t;
   /* 8-byte alignment */
};

struct gamma_trace_rays_push_constants {
   uint64_t base_indices;
   uint64_t trace_infos;
   uint64_t hash_addr;
};

#ifdef VULKAN
#ifdef GAMMA_USA_BDA

#define TYPE(type, align)                                                                                              \
   layout(buffer_reference, buffer_reference_align = align, scalar) buffer type##_ref                                  \
   {                                                                                                                   \
      type value;                                                                                                      \
   };

#define REF(type)  type##_ref
#define DEREF(var) var.value

#define SIZEOF(type) uint32_t(uint64_t(REF(type)(uint64_t(0)) + 1))

#define INDEX(type, ptr, index) REF(type)(uint64_t(ptr) + (index) * SIZEOF(type))

TYPE(uint32_t, 4)
TYPE(gamma_trace_ray_shader_info, 8)

#endif
#else

#undef mat4
#undef vec3

#endif

#endif
