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
typedef struct vk_global_sync_data vk_global_sync_data;
typedef struct vk_bvh_geometry_data vk_bvh_geometry_data;

typedef struct {
   float values[3][4];
} mat3x4;

typedef struct {
   float x;
   float y;
   float z;
} vec3;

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

   /* Persistent-warps task-pool counters (distributed header array with
    * in-place slot reuse).
    *   td_pool_in_flight  - in-flight task count; workers exit when 0.
    *                        Seeded with 1 (root) by the init dispatch.
    *
    * Chunk-scratch slots are recycled via a free-list embedded in the pool
    * (td_pool_chunk_scratch.alloc_state, scanned + CAS-claimed), so no
    * central allocator counter is needed here.
    *
    * Work discovery is a spreading scan of the per-slot header array
    * (pool_header[], I>0 == active) + a distributed atomicAdd claim on
    * the chosen slot -- no single-queue head/tail contention on the hot
    * path.  Slots are reused in place: store_task
    * scans pool_header for a free (TD_POOL_EMPTY) slot and a completed
    * task resets its header to EMPTY, all on the cold path. */
   uint32_t td_pool_in_flight;

   /* Active-leaf scene bounds for the task-pool topdown root, accumulated
    * in the leaf pass (emulated-float, atomic min/max).  Let the root be
    * seeded with its segment + centroid AABB and skip its Phase 0
    * reduction -- the root is the only task that would otherwise need it
    * (children get their bounds via parent->child propagation).  Gated by
    * is_active so they match Phase 0's active-only semantics, separate
    * from min_bounds/max_bounds (which are all-leaves, used by morton). */
   int32_t td_root_seg_min[3];
   int32_t td_root_seg_max[3];
   int32_t td_root_centroid_min[3];
   int32_t td_root_centroid_max[3];
   uint32_t td_root_flags_and;

   /* Remaining global triangle-split allowance for this build, seeded by
    * the driver from the split budget (leaf_count * budget% -- the extra
    * capacity every budget-scaled buffer was sized with).  Split-eval
    * last-finishers claim their grant from it; transiently negative
    * during concurrent claims (claimers return any over-claim), total
    * grants never exceed the seed. */
   int32_t td_split_budget;
   /* Bump allocator for duplicated IR leaf nodes: the j-th split creates
    * its right half at leaf index original_leaf_count + j. */
   uint32_t td_split_leaf_alloc;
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

#ifdef VULKAN

#define VK_FORMAT_UNDEFINED                  0
#define VK_FORMAT_R4G4_UNORM_PACK8           1
#define VK_FORMAT_R4G4B4A4_UNORM_PACK16      2
#define VK_FORMAT_B4G4R4A4_UNORM_PACK16      3
#define VK_FORMAT_R5G6B5_UNORM_PACK16        4
#define VK_FORMAT_B5G6R5_UNORM_PACK16        5
#define VK_FORMAT_R5G5B5A1_UNORM_PACK16      6
#define VK_FORMAT_B5G5R5A1_UNORM_PACK16      7
#define VK_FORMAT_A1R5G5B5_UNORM_PACK16      8
#define VK_FORMAT_R8_UNORM                   9
#define VK_FORMAT_R8_SNORM                   10
#define VK_FORMAT_R8_USCALED                 11
#define VK_FORMAT_R8_SSCALED                 12
#define VK_FORMAT_R8_UINT                    13
#define VK_FORMAT_R8_SINT                    14
#define VK_FORMAT_R8_SRGB                    15
#define VK_FORMAT_R8G8_UNORM                 16
#define VK_FORMAT_R8G8_SNORM                 17
#define VK_FORMAT_R8G8_USCALED               18
#define VK_FORMAT_R8G8_SSCALED               19
#define VK_FORMAT_R8G8_UINT                  20
#define VK_FORMAT_R8G8_SINT                  21
#define VK_FORMAT_R8G8_SRGB                  22
#define VK_FORMAT_R8G8B8_UNORM               23
#define VK_FORMAT_R8G8B8_SNORM               24
#define VK_FORMAT_R8G8B8_USCALED             25
#define VK_FORMAT_R8G8B8_SSCALED             26
#define VK_FORMAT_R8G8B8_UINT                27
#define VK_FORMAT_R8G8B8_SINT                28
#define VK_FORMAT_R8G8B8_SRGB                29
#define VK_FORMAT_B8G8R8_UNORM               30
#define VK_FORMAT_B8G8R8_SNORM               31
#define VK_FORMAT_B8G8R8_USCALED             32
#define VK_FORMAT_B8G8R8_SSCALED             33
#define VK_FORMAT_B8G8R8_UINT                34
#define VK_FORMAT_B8G8R8_SINT                35
#define VK_FORMAT_B8G8R8_SRGB                36
#define VK_FORMAT_R8G8B8A8_UNORM             37
#define VK_FORMAT_R8G8B8A8_SNORM             38
#define VK_FORMAT_R8G8B8A8_USCALED           39
#define VK_FORMAT_R8G8B8A8_SSCALED           40
#define VK_FORMAT_R8G8B8A8_UINT              41
#define VK_FORMAT_R8G8B8A8_SINT              42
#define VK_FORMAT_R8G8B8A8_SRGB              43
#define VK_FORMAT_B8G8R8A8_UNORM             44
#define VK_FORMAT_B8G8R8A8_SNORM             45
#define VK_FORMAT_B8G8R8A8_USCALED           46
#define VK_FORMAT_B8G8R8A8_SSCALED           47
#define VK_FORMAT_B8G8R8A8_UINT              48
#define VK_FORMAT_B8G8R8A8_SINT              49
#define VK_FORMAT_B8G8R8A8_SRGB              50
#define VK_FORMAT_A8B8G8R8_UNORM_PACK32      51
#define VK_FORMAT_A8B8G8R8_SNORM_PACK32      52
#define VK_FORMAT_A8B8G8R8_USCALED_PACK32    53
#define VK_FORMAT_A8B8G8R8_SSCALED_PACK32    54
#define VK_FORMAT_A8B8G8R8_UINT_PACK32       55
#define VK_FORMAT_A8B8G8R8_SINT_PACK32       56
#define VK_FORMAT_A8B8G8R8_SRGB_PACK32       57
#define VK_FORMAT_A2R10G10B10_UNORM_PACK32   58
#define VK_FORMAT_A2R10G10B10_SNORM_PACK32   59
#define VK_FORMAT_A2R10G10B10_USCALED_PACK32 60
#define VK_FORMAT_A2R10G10B10_SSCALED_PACK32 61
#define VK_FORMAT_A2R10G10B10_UINT_PACK32    62
#define VK_FORMAT_A2R10G10B10_SINT_PACK32    63
#define VK_FORMAT_A2B10G10R10_UNORM_PACK32   64
#define VK_FORMAT_A2B10G10R10_SNORM_PACK32   65
#define VK_FORMAT_A2B10G10R10_USCALED_PACK32 66
#define VK_FORMAT_A2B10G10R10_SSCALED_PACK32 67
#define VK_FORMAT_A2B10G10R10_UINT_PACK32    68
#define VK_FORMAT_A2B10G10R10_SINT_PACK32    69
#define VK_FORMAT_R16_UNORM                  70
#define VK_FORMAT_R16_SNORM                  71
#define VK_FORMAT_R16_USCALED                72
#define VK_FORMAT_R16_SSCALED                73
#define VK_FORMAT_R16_UINT                   74
#define VK_FORMAT_R16_SINT                   75
#define VK_FORMAT_R16_SFLOAT                 76
#define VK_FORMAT_R16G16_UNORM               77
#define VK_FORMAT_R16G16_SNORM               78
#define VK_FORMAT_R16G16_USCALED             79
#define VK_FORMAT_R16G16_SSCALED             80
#define VK_FORMAT_R16G16_UINT                81
#define VK_FORMAT_R16G16_SINT                82
#define VK_FORMAT_R16G16_SFLOAT              83
#define VK_FORMAT_R16G16B16_UNORM            84
#define VK_FORMAT_R16G16B16_SNORM            85
#define VK_FORMAT_R16G16B16_USCALED          86
#define VK_FORMAT_R16G16B16_SSCALED          87
#define VK_FORMAT_R16G16B16_UINT             88
#define VK_FORMAT_R16G16B16_SINT             89
#define VK_FORMAT_R16G16B16_SFLOAT           90
#define VK_FORMAT_R16G16B16A16_UNORM         91
#define VK_FORMAT_R16G16B16A16_SNORM         92
#define VK_FORMAT_R16G16B16A16_USCALED       93
#define VK_FORMAT_R16G16B16A16_SSCALED       94
#define VK_FORMAT_R16G16B16A16_UINT          95
#define VK_FORMAT_R16G16B16A16_SINT          96
#define VK_FORMAT_R16G16B16A16_SFLOAT        97
#define VK_FORMAT_R32_UINT                   98
#define VK_FORMAT_R32_SINT                   99
#define VK_FORMAT_R32_SFLOAT                 100
#define VK_FORMAT_R32G32_UINT                101
#define VK_FORMAT_R32G32_SINT                102
#define VK_FORMAT_R32G32_SFLOAT              103
#define VK_FORMAT_R32G32B32_UINT             104
#define VK_FORMAT_R32G32B32_SINT             105
#define VK_FORMAT_R32G32B32_SFLOAT           106
#define VK_FORMAT_R32G32B32A32_UINT          107
#define VK_FORMAT_R32G32B32A32_SINT          108
#define VK_FORMAT_R32G32B32A32_SFLOAT        109
#define VK_FORMAT_R64_UINT                   110
#define VK_FORMAT_R64_SINT                   111
#define VK_FORMAT_R64_SFLOAT                 112
#define VK_FORMAT_R64G64_UINT                113
#define VK_FORMAT_R64G64_SINT                114
#define VK_FORMAT_R64G64_SFLOAT              115
#define VK_FORMAT_R64G64B64_UINT             116
#define VK_FORMAT_R64G64B64_SINT             117
#define VK_FORMAT_R64G64B64_SFLOAT           118
#define VK_FORMAT_R64G64B64A64_UINT          119
#define VK_FORMAT_R64G64B64A64_SINT          120
#define VK_FORMAT_R64G64B64A64_SFLOAT        121

#define VK_INDEX_TYPE_UINT16    0
#define VK_INDEX_TYPE_UINT32    1
#define VK_INDEX_TYPE_NONE_KHR  1000165000
#define VK_INDEX_TYPE_UINT8_EXT 1000265000

#define VK_GEOMETRY_TYPE_TRIANGLES_KHR 0
#define VK_GEOMETRY_TYPE_AABBS_KHR     1
#define VK_GEOMETRY_TYPE_INSTANCES_KHR 2

#define VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR 0
#define VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR 1

#define VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR 1
#define VK_GEOMETRY_INSTANCE_TRIANGLE_FLIP_FACING_BIT_KHR         2
#define VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR                 4
#define VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR              8

#define TYPE(type, align)                                                                                              \
   layout(buffer_reference, buffer_reference_align = align, scalar) buffer type##_ref                                  \
   {                                                                                                                   \
      type value;                                                                                                      \
   };

#define REF(type)  type##_ref
#define VOID_REF   uint64_t
#define NULL       0
#define DEREF(var) var.value

#define SIZEOF(type) uint32_t(uint64_t(REF(type)(uint64_t(0)) + 1))

#define OFFSET(ptr, offset) (uint64_t(ptr) + offset)

#define INFINITY (1.0 / 0.0)
#define NAN      (0.0 / 0.0)
#define NAN_F16  (0.0hf / 0.0hf)

#define INDEX(type, ptr, index) REF(type)(OFFSET(ptr, (index)*SIZEOF(type)))

TYPE(int8_t, 1);
TYPE(uint8_t, 1);
TYPE(int16_t, 2);
TYPE(uint16_t, 2);
TYPE(int32_t, 4);
TYPE(uint32_t, 4);
TYPE(int64_t, 8);
TYPE(uint64_t, 8);

TYPE(float, 4);

TYPE(vec2, 4);
TYPE(vec3, 4);
TYPE(vec4, 4);

TYPE(uvec4, 16);

TYPE(VOID_REF, 8);

TYPE(vk_aabb, 4);

TYPE(key32_id_pair, 4);
TYPE(key64_id_pair, 4);
TYPE(morton_ready_count, 4);

TYPE(vk_accel_struct_serialization_header, 8);

TYPE(vk_ir_header, 4);
TYPE(vk_ir_node, 4);
TYPE(vk_ir_box_node, 4);
TYPE(vk_ir_triangle_node, 4);
TYPE(vk_ir_triangle_node_quad, 4);
TYPE(vk_ir_aabb_node, 4);
TYPE(vk_ir_instance_node, 8);

TYPE(vk_global_sync_data, 4);

TYPE(vk_bvh_geometry_data, 8);

/* A GLSL-adapted copy of VkAccelerationStructureInstanceKHR. */
struct AccelerationStructureInstance {
   mat3x4 transform;
   uint32_t custom_instance_and_mask;
   uint32_t sbt_offset_and_flags;
   uint64_t accelerationStructureReference;
};
TYPE(AccelerationStructureInstance, 8);

TYPE(vk_prefix_scan_partition, 4);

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
#define LEAF_COUNT_OFFSET_ID 6

#define VK_BUILD_FLAG_ALWAYS_ACTIVE (1 << 0)
#define VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS (1 << 1)
#define VK_BUILD_FLAG_64BIT_KEYS (1 << 2)
#define VK_BUILD_FLAG_HAS_QUADS (1 << 3)
#define VK_BUILD_FLAG_TOPDOWN (1 << 4)
/* Top-down builder pipeline variant with the triangle-splitting machinery
 * compiled in (enter/exit bin counters, the split-eval phase, the
 * partition split path).  Builds with a zero split budget use the
 * variant without it, whose codegen -- register allocation included --
 * is unaffected by the splitting code. */
#define VK_BUILD_FLAG_TOPDOWN_SPLITS (1 << 5)
#define VK_BUILD_FLAG_COUNT 6

#define VK_LEAF_BUILD_FLAGS (VK_BUILD_FLAG_ALWAYS_ACTIVE | VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS | \
                             VK_BUILD_FLAG_HAS_QUADS | VK_BUILD_FLAG_TOPDOWN)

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

/* Top-down sort-buffer entry.  The builder never morton-sorts, so the
 * second word of the shared 8-byte sort-buffer slot carries the BRef's
 * fixed primitive count instead of a morton key: the underlying BLAS's
 * leaf count for a TLAS, 1 for a BLAS.  The SAH cost weights each BRef
 * by num_prims, and the count rides along in the slot through every
 * partition -- so no separate per-BRef array is needed.  Layout-
 * compatible with key32_id_pair {id, key}. */
struct td_bref {
   uint32_t id;
   uint32_t num_prims;
};
#ifdef VULKAN
TYPE(td_bref, 4);
#endif

/* SAH bin: emulated-float AABBs (atomic min/max friendly), bin count,
 * and per-bin primitive count.  Used by the SAH binning step both in
 * LDS (single-WG) and in the per-task scratch slot (multi-WG). */
#ifndef VULKAN
typedef struct sah_bin sah_bin;
#endif
struct sah_bin {
   int32_t aabb_min[3];
   int32_t aabb_max[3];
   uint32_t count;
   uint32_t num_prims;
   /* Bin of the ref's AABB min/max coordinate (same grid as count's
    * centroid bin, clamped).  The straddler count at the boundary between
    * bins k and k+1 is prefix(enter, k) - prefix(exit, k): refs whose box
    * begins at or before k but ends after it.  Lets the binning
    * last-finisher skip the split-eval phase when the chosen plane has no
    * straddlers at all. */
   uint32_t enter;
   uint32_t exit;
};

/* Sentinel pool-slot index returned by find_and_claim in out_slot when no
 * task was claimed (callers test the bool return, so the value is
 * informational).  0xFFFFFFFF is safe because real slot indices are
 * bounded by pool_size, which is bounded by sort_leaf_count. */
#define TD_POOL_SLOT_INVALID 0xFFFFFFFFu

/* Per-slot header states for the reuse scheme (pool_header is int32),
 * following the Vinkler 2013 paper's "I <= -BIG_INT" empty range:
 *   > 0                   - active task (== chunks claimable).
 *   TD_POOL_LOCKED (0)    - paper's "locked" state.  Doubles as a
 *                           drained/in-progress task (claims drive the
 *                           header down to 0 or just below) and the
 *                           transient "CAS-claimed for write, not yet
 *                           published" marker.  Neither find_and_claim
 *                           (acts on > 0) nor store_task (acts on the
 *                           empty range) touches it, so the two uses
 *                           never collide.
 *   <= TD_POOL_EMPTY      - empty/free slot (a *range*, not a single
 *                           value).  Stray decrements from late claimers
 *                           on a slot freed in their scan->atomic window
 *                           push the value MORE negative -- still in the
 *                           empty range, still skipped by the scan, no
 *                           corruption.  store_task reads the current
 *                           value and CAS-claims it; if a concurrent
 *                           stray bumped it, the CAS retries with the
 *                           new value.
 *
 * Sizing -BIG_INT = -(1 << 30): all of (a) far below any drained value
 * (a header drops by at most stray_count * max_batch, bounded by
 * persistent_W * leaf_count, well under 2^30 for any realistic TLAS), so
 * a drained task is never mistaken for empty; (b) far above INT32_MIN, so
 * a slot already in the empty range absorbing further stray decrements
 * cannot underflow. */
#define TD_POOL_LOCKED 0
#define TD_POOL_EMPTY  (-(1 << 30))

/* Per-task entry in the persistent-warps task pool.  Contains the task
 * descriptor (BRef segment + parent linkage) plus multi-phase chunk
 * state.  Single-warp small tasks (count < threshold or scratch slot
 * exhausted) set scratch_slot == TD_POOL_SCRATCH_SLOT_NONE; the worker
 * processes all phases inline without consulting `phase`.
 *
 * Multi-chunk tasks cycle through TD_PHASE_BINNING → TD_PHASE_PARTITION,
 * with TD_PHASE_SPLIT_EVAL in between when the task is a triangle-split
 * candidate (splits pipeline variant, see topdown_taskpool.comp).  The
 * SAH plane pick and the box-node/spawn work are small and folded into
 * the binning and partition last-finishers respectively.  Each phase
 * advance rewrites unfinished_chunks / phase and republishes the slot's
 * header with the new claimable chunk count.
 */
struct td_pool_task {
   uint32_t start;            /* start of this task's RANGE in the level's sort buffer */
   uint32_t count;            /* valid BRef count within the range */
   /* Range size (>= count).  The slack beyond count is empty space for
    * triangle splitting to grow into (Ganestam-Doggett rebalancing: each
    * child inherits a share of its parent's slack proportional to its ref
    * count).  The valid refs sit contiguously at the FRONT of the range
    * (a left child, written ascending by the parent's partition) or at
    * the BACK (a right child, written descending) -- refs_at_back picks;
    * dst writes always span the full range, front/back toward the middle. */
   uint32_t space;
   uint32_t refs_at_back;
   uint32_t parent_id;        /* ir_node_id of the parent box node */
   uint32_t child_index;      /* 0 or 1: which child slot of the parent */
   uint32_t level;            /* tree level (picks src/dst ping-pong) */
   uint32_t phase;            /* TD_PHASE_* (chunked phases) */
   int32_t unfinished_chunks; /* decremented by finishers; last-to-zero advances */
   uint32_t scratch_slot;     /* index into pool_chunk_scratch[], or _NONE */
   /* Note: the claim counter lives in pool_header[slot] (the distributed
    * header array), not here -- claimers atomicAdd that per-slot int. */
   /* Parent->child bounds seed: every task's segment + centroid AABB and
    * cull flags, so the worker never reduces them itself.  Written by the
    * parent at spawn (from its partition-time per-child reduction: registers
    * for an inline parent, scratch lc_/rc_ for a chunked parent) or by the
    * root init (from the leaf pass's td_root_*).  Plain float -- one writer
    * per slot, no atomics.  The chunked path reads seed_centroid_* for its
    * bin coefficients, and seed_seg + seed_flags for the box node; the
    * inline path reads all of them in place of its Stage-1 reduction. */
   float seed_seg_min[3];
   float seed_seg_max[3];
   float seed_centroid_min[3];
   float seed_centroid_max[3];
   uint32_t seed_flags;
};

#define TD_POOL_SCRATCH_SLOT_NONE 0xFFFFFFFFu

/* Lifecycle state of a chunk-scratch slot (td_pool_chunk_scratch.alloc_state)
 * for the recycling free-list.  alloc_chunk_scratch_slot CAS-claims a FREE
 * slot to BUSY; advance_phase_1 returns it to FREE once the task's children
 * have copied out their propagated bounds. */
#define TD_POOL_SCRATCH_FREE 0u
#define TD_POOL_SCRATCH_BUSY 1u

/* Fallback persistent-warps dispatch size (W) for the task-pool main
 * loop, used when the driver leaves build_args.topdown_persistent_wg_count
 * at 0.  The distributed pool scales with wave count, so W should be
 * sized by the driver to fill the device (e.g. compute units x waves
 * per unit); 1280 waves == an 80-CU GPU at 16 waves per CU at warp
 * width 64.  The build is deadlock-free at any W. */
#define TD_POOL_PERSISTENT_WG_COUNT_DEFAULT 1280

/* Number of per-task scratch slots for the chunked phases.  Bounded by
 * the count of tasks chunked at the same time; a task that finds no free
 * scratch slot at spawn time falls back to single-warp processing.  Kept
 * small -- each slot is one td_pool_chunk_scratch, recycled in place. */
#define TD_POOL_SCRATCH_SLOTS 64

/* Vinkler 2013 work-chunk model.  A work chunk is exactly one warp
 * pass (subgroup_size BRefs), so a task of N BRefs is
 * ceil(N / subgroup_size) chunks -- no chunk-size or max-chunk-count
 * constant, the granularity is the hardware warp width.
 *
 * A warp claims a *batch* of N_w chunks per atomic decrement of the
 * task header (Eq. 1):
 *
 *   N_w = clamp(total_chunks / W + 1,
 *               TD_POOL_K_MIN, total_chunks)
 *
 * where W is the persistent-warp dispatch size
 * (topdown_pool_args.persistent_wg_count), so a phase drains in ~W
 * claim batches regardless of task size, while every persistent warp
 * can pile onto a big near-root task.  K_MIN doubles as the inline shortcut threshold:
 * a task that would have fewer than K_MIN chunks
 * (< K_MIN * subgroup_size BRefs) skips the pool and runs single-warp.
 * The paper uses 14; 3 was empirically faster here. */
#define TD_POOL_K_MIN 3u

/* Chunked task phases (td_pool_task.phase). */
#define TD_PHASE_BINNING    0u
#define TD_PHASE_SPLIT_EVAL 1u
#define TD_PHASE_PARTITION  2u

/* SBVH overlap gate (Stich et al. 2009 Sec. 4.5): the split-eval phase is
 * only attempted when the chosen object split's children overlap by more
 * than this fraction of the ROOT box's surface area (lambda = SA(B1 ^ B2)
 * > alpha * SA(root)).  Overlap deep in the tree is small relative to the
 * root and affects few rays, so most split attempts concentrate near the
 * top, where they pay.  The paper found alpha = 1e-5 reaches practically
 * all of the attainable SAH improvement across scenes.  A tiny positive
 * value (e.g. 1e-30) effectively disables the gate: any task with
 * straddlers has lambda > 0. */
#define TD_SPLIT_EVAL_ALPHA 1e-5

/* SAH bin count for the task-pool builder.  One bin per subgroup lane,
 * capped at 32 (TD_POOL_MAX_BINS), so the lane-per-bin sweep in
 * evaluate_sah_axis always maps a bin to a lane.
 * The per-slot scratch bins[] (td_pool_chunk_scratch, below) is sized for
 * TD_POOL_MAX_BINS so its layout is a compile-time constant the host can
 * size with sizeof(); a narrow-subgroup build just leaves the upper bins
 * untouched.  The LDS bins[] is sized to the active TD_POOL_BINS. */
#define TD_POOL_MAX_BINS 32
#ifdef VULKAN
/* The min() builtin is not foldable into a constant-integer array size by
 * glslang, but the MIN2 ternary (mirroring src/util/macros.h, which isn't
 * in the shader include path) is -- so TD_POOL_BINS can size the LDS bins[]. */
#ifndef MIN2
#define MIN2(A, B) ((A) < (B) ? (A) : (B))
#endif
#define TD_POOL_BINS MIN2(SUBGROUP_SIZE, TD_POOL_MAX_BINS)

#endif

/* Per-task scratch slot for the chunked phases.  Holds only the chunked
 * working state -- the task's OWN segment + centroid AABB and flags are NOT
 * here; they live in the task descriptor's seed_* (filled by the parent or
 * the root init), which the chunked phases read directly.  This slot holds:
 *   - bins[BINS*3]: SAH bins, populated by binning via atomic min/max/add.
 *   - split_axis/bin/force_median: written by the binning last-finisher.
 *   - part_left/part_right: the single-pass partition's front/back
 *     dst-offset cursors; their final values are the child sizes.
 *   - lc_/rc_ child-bound accumulators: each chunk atomic-merges its
 *     left/right subset's segment + centroid AABB and flags here, so the
 *     partition last-finisher can write each child's seed (descriptor).
 *
 * The C side strides this pool with sizeof(struct td_pool_chunk_scratch)
 * and the shader with the typed INDEX() macro (glslang computes the same
 * layout from the struct), so no hand-summed size constant is needed.
 */
struct td_pool_chunk_scratch {
   /* Slot lifecycle state for the recycling free-list: TD_POOL_SCRATCH_FREE
    * or TD_POOL_SCRATCH_BUSY.  Recycled in place -- a completed task frees
    * its slot in advance_phase_1, so over a build the pool serves far more
    * chunked tasks than its TD_POOL_SCRATCH_SLOTS size. */
   uint32_t alloc_state;
   /* SAH bins (sah_bin = 32 B, TD_POOL_MAX_BINS * 3 = 96 entries = 3072 B).
    * Sized for the max bin count; a narrow-subgroup build (TD_POOL_BINS <
    * TD_POOL_MAX_BINS) touches only the first 3 * TD_POOL_BINS entries. */
   sah_bin bins[TD_POOL_MAX_BINS * 3];
   /* SAH split decision: set by the phase-0 last-finisher (advance_phase_0),
    * read by the phase-1 partition chunks. */
   uint32_t split_axis;
   uint32_t split_bin;
   uint32_t force_median;
   /* Phase-1 single-pass partition cursors: left grows from the front,
    * right from the back; final values are the child sizes. */
   uint32_t part_left;
   uint32_t part_right;
   /* Phase-1 child-bound accumulators (parent->child AABB propagation):
    * each chunk reduces its primitives' segment + centroid AABB and flags
    * per side and atomic-merges here, so a chunked child can be seeded
    * with its bounds at spawn time and skip its own Stage 1 bounds
    * reduction.  Emulated-float for atomic min/max, like the phase-0 bins. */
   int32_t lc_seg_min[3];
   int32_t lc_seg_max[3];
   int32_t lc_centroid_min[3];
   int32_t lc_centroid_max[3];
   uint32_t lc_flags_and;
   int32_t rc_seg_min[3];
   int32_t rc_seg_max[3];
   int32_t rc_centroid_min[3];
   int32_t rc_centroid_max[3];
   uint32_t rc_flags_and;
   /* Split-evaluation (TD_PHASE_SPLIT_EVAL) accumulators, valid only for
    * tasks that run the eval phase (inited by advance_phase_0).  Six sets
    * at the chosen plane, Ganestam-Doggett terminology: D = disjoint refs
    * (AABB entirely on one side), O = straddling refs binned by midpoint
    * side (their full AABBs), S = the two split-clipped halves of each
    * straddler (each straddler contributes one AABB to BOTH sides; the
    * splits variant is only built for triangle-only geometry, so every
    * straddler is splittable).  Emulated-float for atomic min/max. */
   int32_t se_dl_min[3];
   int32_t se_dl_max[3];
   int32_t se_dr_min[3];
   int32_t se_dr_max[3];
   int32_t se_ol_min[3];
   int32_t se_ol_max[3];
   int32_t se_or_min[3];
   int32_t se_or_max[3];
   int32_t se_sl_min[3];
   int32_t se_sl_max[3];
   int32_t se_sr_min[3];
   int32_t se_sr_max[3];
   uint32_t se_n_dl;
   uint32_t se_n_dr;
   uint32_t se_n_ol;      /* straddlers with midpoint left */
   uint32_t se_n_or;
   /* Split execution state for the partition phase: how many straddlers
    * this task may actually split (claimed from the global
    * td_split_budget by the split-eval last-finisher; 0 when eval was
    * skipped, lost, or the budget ran dry) and the atomic consumption
    * counter partition chunks claim slots from. */
   uint32_t split_grant;
   uint32_t split_taken;
};

#define VK_TOPDOWN_BUILD_FLAGS \
   (VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS | VK_BUILD_FLAG_TOPDOWN_SPLITS)

/* Push constants for the task-pool topdown shader:
 * a pool of task descriptors (pool_tasks) and a parallel per-slot header
 * array (pool_header, int32: I>0 == active, == chunks left for the
 * current phase).  Work discovery is a spreading scan of pool_header;
 * the claim is a distributed atomicAdd on the chosen slot -- the hot
 * path has no shared head/tail.
 * Slots are reused in place: store_task scans pool_header for a free
 * (TD_POOL_EMPTY) slot, and completed tasks reset their header to EMPTY.
 * Work discovery scans the whole pool [0, pool_size).  pool_size =
 * leaf_count / 3: every stored task covers a disjoint segment of >= 3
 * leaves (trivial children resolve inline at spawn and are never
 * stored), so no bound or DFS bias is needed and the spreading scan can
 * use the full frontier.
 */
struct topdown_pool_args {
   REF(vk_ir_header) header;
   VOID_REF bvh;                    /* IR nodes base address */
   REF(td_bref) sort_buffer_0;
   REF(td_bref) sort_buffer_1;
   VOID_REF pool_tasks;             /* td_pool_task[pool_size] */
   VOID_REF pool_header;            /* int32_t[pool_size], per-slot state */
   VOID_REF pool_chunk_scratch;     /* td_pool_chunk_scratch[TD_POOL_SCRATCH_SLOTS] */
   uint32_t internal_node_offset;
   uint32_t ir_leaf_size;
   uint32_t original_leaf_count;
   uint32_t max_leaf_count;         /* original_leaf_count + split budget: capacity
                                     * of the sort/IR-leaf buffers and the root
                                     * task's range (space) */
   uint32_t pool_size;
   uint32_t init_mode;              /* 1 = init dispatch (clear headers, seed root); 0 = main build */
   uint32_t persistent_wg_count;    /* W: workgroup count of the main-loop dispatch */
   float split_alpha;               /* SBVH overlap gate: min child-overlap
                                     * area as a fraction of the root box's
                                     * surface area for split-eval to run
                                     * (TD_SPLIT_EVAL_ALPHA when the driver
                                     * passes 0) */
};

#endif
