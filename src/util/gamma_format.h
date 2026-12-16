/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdint.h>
#include "vulkan/vulkan_core.h"

enum gamma_driver {
   gamma_driver_radv,
};

struct gamma_header {
   uint32_t version;
   enum gamma_driver driver;
   uint64_t chunk_count;
};

#define GAMMA_CHUNK_TYPE_DRIVER_BIT (1u << 31)

enum gamma_chunk_type {
   gamma_chunk_type_acceleration_structure,
   gamma_chunk_type_build_info,
   gamma_chunk_type_trace_rays_info,
};

struct gamma_chunk_header {
   /* enum gamma_chunk_type or driver-specific type if GAMMA_CHUNK_TYPE_DRIVER_BIT is set */
   uint32_t type;
   uint64_t size;
};

struct gamma_acceleration_structure_header {
   uint64_t address;
   uint64_t allocated_size;
   uint64_t compacted_size;
   VkAccelerationStructureTypeKHR type;
   VkGeometryTypeKHR geometry_type;
   VkBuildAccelerationStructureFlagsKHR build_flags;
   uint32_t geometry_count;
   uint32_t name_size;
};

/* Source data info for rebuilding the same acceleration
 * structure
 */

struct gamma_acceleration_structure_triangle_primitive {
   float coords[3][3];
};

struct gamma_acceleration_structure_aabb_primitive {
   float min[3];
   float max[3];
};

struct gamma_acceleration_structure_geometry_info {
   uint32_t primitive_count;
   VkGeometryFlagsKHR geometry_flags;
   /* If part of a build_info chunk, followed by primitive_count primitives */
};

struct gamma_acceleration_structure_build_info_header {
   uint32_t dst_acceleration_structure_id;
   VkGeometryTypeKHR geometry_type;
   VkBuildAccelerationStructureFlagsKHR build_flags;
   uint32_t geometry_count;
   /* followed by geometry_count instances of
    * gamma_acceleration_structure_geometry_data
    */
};

struct gamma_trace_ray_info {
   uint32_t accel_struct;
   float origin[3];
   float tmin;
   float direction[3];
   float tmax;
   uint32_t flags : 16;
   uint32_t cull_mask : 8;
   uint32_t unused : 8;
   float t;
};

struct gamma_trace_rays_invocation_info_header {
   uint32_t ray_count;
   /* followed by ray_count instances of gamma_trace_ray_info */
};

struct gamma_trace_rays_info_header {
   uint32_t invocation_count;
   /* followed by invocation_count instances of gamma_trace_rays_invocation_info_header */
};
