/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ctn_nir_intrinsics.h"

#include "bvh_defines.h"

#define VK_USED_BUILD_FLAGS RADV_HEADER_BUILD_FLAGS

#include "c_bvh_helpers.h"

nir_constant struct {
   uint32_t subgroup_size;
   uint32_t bvh_bounds_offset;
   uint32_t build_flags;
   uint32_t root_flags_offset;
   uint32_t morton_sort_wg_size;
   uint32_t morton_sort_kvs_per_thread;
} spec_constants;

nir_push_const struct header_args args;

__attribute__((__compute_entry)) void
main()
{
   unsigned3 global_id = load_global_invocation_id();

   struct radv_header_init_data data = args.headers[global_id.x];

   if (RADV_TEST_BUILD_FLAG_BVH8) {
      nir_global struct radv_accel_struct_header_gfx12 *header = (struct radv_accel_struct_header_gfx12 *)(data.dst);
      header->update_dispatch_size[0] =
         ((data.src->dst_node_offset - data.internal_nodes_offset) / (uint32_t)sizeof(struct radv_gfx12_box_node) + 1) *
         8;
      header->update_dispatch_size[1] = 1;
      header->update_dispatch_size[2] = 1;
   }

   uint32_t compacted_size = data.bvh_offset + data.src->dst_node_offset;

   uint32_t blas_addrs_size = 0;
   if (data.type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR)
      blas_addrs_size = data.primitive_count * (uint32_t)sizeof(uint64_t);

   uint32_t serialization_size =
      compacted_size + align((uint32_t)sizeof(struct radv_accel_struct_serialization_header) + blas_addrs_size, 128);

   uint32_t size =
      serialization_size - (uint32_t)sizeof(struct radv_accel_struct_serialization_header) - blas_addrs_size;


   data.dst->compacted_size = compacted_size;
   data.dst->serialization_size = serialization_size;
   data.dst->copy_dispatch_size[0] = DIV_ROUND_UP(compacted_size, 16 * 64);
   data.dst->copy_dispatch_size[1] = 1;
   data.dst->copy_dispatch_size[2] = 1;
   data.dst->size = size;
   data.dst->geometry_type = data.geometry_type;
   data.dst->geometry_count = data.geometry_count;
   data.dst->leaf_nodes_offset = data.bvh_offset + sizeof(struct radv_bvh_box32_node);
   data.dst->primitive_count = data.primitive_count;
   data.dst->instance_count =
      (data.type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR ? data.primitive_count : 0u);
   data.dst->leaf_node_offsets_offset = data.leaf_node_offsets_offset;
   data.dst->build_flags = data.build_flags;
   data.dst->type = data.type;
}
