/*
 * Copyright © 2021 Bas Nieuwenhuizen
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#ifndef BVH_VK_BVH_H
#define BVH_VK_BVH_H

#define vk_ir_node_triangle 0
#define vk_ir_node_internal 1
#define vk_ir_node_instance 2
#define vk_ir_node_aabb     3

#define VK_GEOMETRY_OPAQUE (1u << 31)

#ifdef VULKAN
#define VK_UUID_SIZE 16
#else
#include <vulkan/vulkan.h>
typedef struct vk_ir_node vk_ir_node;
typedef struct vk_ir_triangle_node vk_ir_triangle_node;
typedef struct vk_ir_aabb_node vk_ir_aabb_node;
typedef struct vk_ir_instance_node vk_ir_instance_node;
typedef struct vk_ir_header vk_ir_header;
typedef struct morton_ready_count morton_ready_count;
typedef struct key32_id_pair key32_id_pair;
typedef struct key64_id_pair key64_id_pair;
typedef struct vk_prefix_scan_partition vk_prefix_scan_partition;
typedef struct vk_global_sync_data vk_global_sync_data;
typedef struct vk_bvh_geometry_data vk_bvh_geometry_data;
typedef struct triangle_vertices triangle_vertices;
typedef struct triangle_indices triangle_indices;

#ifdef C_TO_NIR
typedef float4 mat3x4[3];
typedef float3 vec3;
typedef float4 vec4;
typedef float4 mat4[4];
typedef float3 mat3[3];
#else
typedef struct {
   float values[3][4];
} mat3x4;

typedef struct {
   float x;
   float y;
   float z;
} vec3;
#endif

typedef struct vk_aabb vk_aabb;
#endif

struct vk_aabb {
   vec3 min;
   vec3 max;
};

/* This is the header structure for serialized acceleration structures, as
 * defined by the Vulkan spec.
 */
struct vk_accel_struct_serialization_header {
   uint8_t driver_uuid[VK_UUID_SIZE];
   uint8_t accel_struct_compat[VK_UUID_SIZE];
   uint64_t serialization_size;
   uint64_t deserialization_size;
   uint64_t instance_count;
#ifndef VULKAN
   uint64_t instances[];
#endif
};

struct vk_global_sync_data {
   uint32_t task_counts[2];
   uint32_t task_started_counter;
   uint32_t task_done_counter;
   uint32_t current_phase_start_counter;
   uint32_t current_phase_end_counter;
   uint32_t phase_index;
   /* If this flag is set, the shader should exit
    * instead of executing another phase */
   uint32_t next_phase_exit_flag;
};

struct vk_ir_header {
   int32_t min_bounds[3];
   int32_t max_bounds[3];
   uint32_t active_leaf_count;
   uint32_t tmp_active_leaf_count;
   /* Indirect dispatch dimensions for the encoder.
    * ir_internal_node_count is the thread count in the X dimension,
    * while Y and Z are always set to 1. */
   uint32_t ir_internal_node_count;
   uint32_t dispatch_size_y;
   uint32_t dispatch_size_z;
   vk_global_sync_data sync_data;
   /* Generic offset used by the driver during encoding
    * to write HW nodes in a compact way.
    */
   uint32_t dst_node_offset;
   /* Same as dst_node_offset but only useful if the driver
    * uses a separate memory section for leaf nodes.
    */
   uint32_t dst_leaf_node_offset;
   /* Additional fields for the driver to use during encode. */
   uint32_t driver_internal[6];
};

struct vk_ir_node {
   vk_aabb aabb;
};

#define VK_UNKNOWN_BVH_OFFSET 0xFFFFFFFF
#define VK_NULL_BVH_OFFSET    0xFFFFFFFE

/* Box node contains only opaque leaves */
#define VK_BVH_BOX_FLAG_ONLY_OPAQUE  0x1
/* Box node contains no opaque leaves */
#define VK_BVH_BOX_FLAG_NO_OPAQUE    0x2

#define VK_BVH_BOX_FLAGS_INV_CULL_MASK_SHIFT 2

struct vk_ir_box_node {
   vk_ir_node base;
   uint32_t children[2];
   uint32_t bvh_offset;
   uint32_t flags;
};

struct vk_ir_aabb_node {
   vk_ir_node base;
   uint32_t primitive_id;
   uint32_t geometry_id_and_flags;
};

struct vk_ir_triangle_node {
   vk_ir_node base;
   float coords[3][3];
   uint32_t triangle_id;
   uint32_t geometry_id_and_flags;
};

#define VK_QUAD_TRIANGLE_ID_UNUSED 0xffffffff

struct vk_ir_triangle_node_quad {
   /*
    * [0, 27]: primitive_id1
    * [28,29]: triangle0_shared_edge
    * [30,31]: triangle1_shared_edge
    */
   uint32_t triangle_id;
   float coords[3];
};

struct vk_ir_instance_node {
   vk_ir_node base;
   /* See radv_bvh_instance_node */
   uint64_t base_ptr;
   uint32_t custom_instance_and_mask;
   uint32_t sbt_offset_and_flags;
   mat3x4 otw_matrix;
   uint32_t instance_id;
   /* The root node's flags. */
   uint32_t root_flags;
};

#define VK_BVH_INVALID_NODE 0xFFFFFFFF

/* If the task index is set to this value, there is no
 * more work to do. */
#define TASK_INDEX_INVALID 0xFFFFFFFF

struct vk_bvh_geometry_data {
   uint64_t data;
   uint64_t indices;
   uint64_t transform;

   uint32_t geometry_id;
   uint32_t geometry_type;
   uint32_t first_id;
   uint32_t stride;
   uint32_t vertex_format;
   uint32_t index_format;
};

struct key32_id_pair {
   uint32_t id;
   uint32_t key;
};

struct key64_id_pair {
   uint32_t id;
   uint32_t key_lo;
   uint32_t key_hi;
};

struct vk_prefix_scan_partition {
   uint32_t aggregate;
   uint32_t inclusive_sum;
};

struct morton_ready_count {
   uint32_t ready;
   uint32_t done;
};

#if defined(C_TO_NIR)

#define REF(type) nir_global type *
#define VOID_REF  nir_global void *

#define INFINITY (1.0f / 0.0f)
#define NAN      (0.0f / 0.0f)
#define NAN_F16  (0.0h / 0.0h)


#else

#define REF(type) uint64_t
#define VOID_REF  uint64_t

#endif

#define SUBGROUP_SIZE_ID 0
#define BVH_BOUNDS_OFFSET_ID 1
#define BUILD_FLAGS_ID 2
#define ROOT_FLAGS_OFFSET_ID 3
#define MORTON_SORT_WORKGROUP_SIZE_ID 4
#define MORTON_SORT_KVS_PER_THREAD_ID 5

#define VK_BUILD_FLAG_ALWAYS_ACTIVE (1 << 0)
#define VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS (1 << 1)
#define VK_BUILD_FLAG_64BIT_KEYS (1 << 2)
#define VK_BUILD_FLAG_HAS_QUADS (1 << 3)
#define VK_BUILD_FLAG_COUNT 4

#define VK_LEAF_BUILD_FLAGS (VK_BUILD_FLAG_ALWAYS_ACTIVE | VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS | \
                             VK_BUILD_FLAG_HAS_QUADS)

struct leaf_args {
   VOID_REF bvh;
   REF(vk_ir_header) header;
   VOID_REF ids;

   vk_bvh_geometry_data geom_data;
};

#define VK_MORTON_BUILD_FLAGS (VK_BUILD_FLAG_64BIT_KEYS)

struct morton_sort_args {
   VOID_REF bvh;
   REF(vk_ir_header) header;
   VOID_REF ids_even;
   VOID_REF ids_odd;
   REF(morton_ready_count) counts;
   uint32_t leaf_count;
};

#define LBVH_RIGHT_CHILD_BIT_SHIFT 29
#define LBVH_RIGHT_CHILD_BIT       (1 << LBVH_RIGHT_CHILD_BIT_SHIFT)

struct lbvh_node_info {
   /* Number of children that have been processed (or are invalid/leaves) in
    * the lbvh_generate_ir pass.
    */
   uint32_t path_count;

   uint32_t children[2];
   uint32_t parent;
};

#define VK_LBVH_MAIN_BUILD_FLAGS (VK_BUILD_FLAG_64BIT_KEYS)

struct lbvh_main_args {
   VOID_REF bvh;
   VOID_REF src_ids;
   VOID_REF node_info;
   REF(vk_ir_header) header;
   uint32_t internal_node_base;
};

#define VK_LBVH_GENERATE_IR_BUILD_FLAGS (VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS)

struct lbvh_generate_ir_args {
   VOID_REF bvh;
   VOID_REF node_info;
   REF(vk_ir_header) header;
   uint32_t internal_node_base;
};

#define PLOC_WORKGROUP_SIZE 1024

#define VK_PLOC_BUILD_FLAGS (VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS | VK_BUILD_FLAG_64BIT_KEYS)

struct ploc_args {
   VOID_REF bvh;
   VOID_REF prefix_scan_partitions;
   REF(vk_ir_header) header;
   VOID_REF ids_0;
   VOID_REF ids_1;
   uint32_t internal_node_offset;
};

#define VK_HPLOC_BUILD_FLAGS (VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS | VK_BUILD_FLAG_64BIT_KEYS)

struct hploc_args {
   REF(vk_ir_header) header;
   VOID_REF bvh;
   REF(key32_id_pair) ids;
   VOID_REF ranges;
   uint32_t internal_node_base;
};

#define PAIR_TRIANGLES_WORKGROUP_SIZE 256

#define VK_PAIR_TRIANGLES_BUILD_FLAGS (VK_BUILD_FLAG_64BIT_KEYS)

struct pair_triangles_args {
   VOID_REF bvh;
   REF(vk_ir_header) header;
   VOID_REF src_ids;
   REF(vk_prefix_scan_partition) prefix_scan_partitions;
};

#define VK_ID_PREFIX_SUM_BUILD_FLAGS (VK_BUILD_FLAG_64BIT_KEYS)

struct id_prefix_sum_args {
   REF(vk_ir_header) header;
   VOID_REF src_ids;
   VOID_REF dst_ids;
   REF(vk_prefix_scan_partition) prefix_scan_partitions;
};

#endif
