/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ctn_nir_intrinsics.h"

nir_constant struct {
   uint32_t subgroup_size;
   uint32_t bvh_bounds_offset;
   uint32_t build_flags;
   uint32_t root_flags_offset;
   uint32_t morton_sort_wg_size;
   uint32_t morton_sort_kvs_per_thread;
} spec_constants;

#include "vk_bvh_defines.h"
#define VK_USED_BUILD_FLAGS VK_PAIR_TRIANGLES_BUILD_FLAGS
#include "vk_bvh_helpers_c.h"

__attribute__((__workgroup_size(PAIR_TRIANGLES_WORKGROUP_SIZE, 1, 1)));

nir_push_const struct pair_triangles_args args;

nir_shared uint32_t subgroup_sums[PAIR_TRIANGLES_WORKGROUP_SIZE / spec_constants.subgroup_size];
nir_shared uint32_t shared_aggregate_sum;

/* specialization: Assure if we can really merge the primitives with driver
 * specific constraints.
 */
void
driver_should_merge_primitives(bool *should_merge, uint32_t tri0_id, uint32_t tri1_id);

__attribute__((__compute_entry)) void
main()
{
   unsigned3 global_invocation_id = load_global_invocation_id();
   unsigned3 local_invocation_id = load_local_invocation_id();
   if (local_invocation_id.x == 0)
      shared_aggregate_sum = 0;

   uint32_t global_id = global_invocation_id.x;

   if (global_id == 0)
      args.header->tmp_active_leaf_count = args.header->active_leaf_count;

   nir_global struct key32_id_pair *key32_id = &((nir_global struct key32_id_pair *)args.src_ids)[global_id];
   nir_global struct key64_id_pair *key64_id = &((nir_global struct key64_id_pair *)args.src_ids)[global_id];

   uint32_t id = VK_BVH_INVALID_NODE;
   if (global_id < args.header->active_leaf_count) {
      if (VK_TEST_BUILD_FLAG_64BIT_KEYS)
         id = key64_id->id;
      else
         id = key32_id->id;
   }

   if (id != VK_BVH_INVALID_NODE) {
      nir_global struct vk_ir_triangle_node *triangle_ptr = (struct vk_ir_triangle_node *)(args.bvh + ir_id_to_offset(id));
      vk_ir_triangle_node triangle = *triangle_ptr;

      float3 v0 = { triangle.coords[0][0], triangle.coords[0][1], triangle.coords[0][2] };
      float3 v1 = { triangle.coords[1][0], triangle.coords[1][1], triangle.coords[1][2] };
      float3 v2 = { triangle.coords[2][0], triangle.coords[2][1], triangle.coords[2][2] };

      struct vk_aabb bounds = triangle.base.aabb;

      while (true) {
         uint32_t target_invocation = ballot_find_lsb((unsigned4)ballot(true));
         uint32_t target_id = shuffle(triangle.triangle_id, target_invocation);
         uint32_t target_geometry_id_and_flags = shuffle(triangle.geometry_id_and_flags, target_invocation);
         if (triangle.geometry_id_and_flags != target_geometry_id_and_flags)
            continue;

         vec3 target_v0 = shuffle(v0, target_invocation);
         vec3 target_v1 = shuffle(v1, target_invocation);
         vec3 target_v2 = shuffle(v2, target_invocation);

         uint32_t shared_edges = 0xffffffff;
         if (v0 == target_v1 && v1 == target_v0)
            shared_edges = (0 << 2) | 0;
         else if (v1 == target_v1 && v2 == target_v0)
            shared_edges = (1 << 2) | 0;
         else if (v2 == target_v1 && v0 == target_v0)
            shared_edges = (2 << 2) | 0;
         else if (v0 == target_v2 && v1 == target_v1)
            shared_edges = (0 << 2) | 1;
         else if (v1 == target_v2 && v2 == target_v1)
            shared_edges = (1 << 2) | 1;
         else if (v2 == target_v2 && v0 == target_v1)
            shared_edges = (2 << 2) | 1;
         else if (v0 == target_v0 && v1 == target_v2)
            shared_edges = (0 << 2) | 2;
         else if (v1 == target_v0 && v2 == target_v2)
            shared_edges = (1 << 2) | 2;
         else if (v2 == target_v0 && v0 == target_v2)
            shared_edges = (2 << 2) | 2;

         uint32_t v3_index = ((shared_edges >> 2) + 2) % 3;
         float3 v3 = { triangle.coords[v3_index][0], triangle.coords[v3_index][1], triangle.coords[v3_index][2] };

         bool should_merge = shared_edges != 0xffffffff && load_subgroup_invocation() != target_invocation;
         driver_should_merge_primitives(&should_merge, target_id, triangle.triangle_id);
         if (should_merge) {
            vk_aabb merged_aabb;
            merged_aabb.min = op_fmin(bounds.min, v3);
            merged_aabb.max = op_fmax(bounds.max, v3);
            float surface_area = aabb_half_surface_area(merged_aabb);
            float min_surface_area = reduce(surface_area, nir_op_umin, 0);
            if (surface_area != min_surface_area)
               should_merge = false;
         }

         unsigned4 merge_mask = ballot(should_merge);
         bool4 merge_cond = merge_mask == 0;
         if (merge_cond.x && merge_cond.y && merge_cond.z && merge_cond.w) {
            if (load_subgroup_invocation() == target_invocation)
               break;
            else
               continue;
         }

         uint32_t merge_invocation = ballot_find_lsb(merge_mask);
         v3 = shuffle(v3, merge_invocation);
         shared_edges = shuffle(shared_edges, merge_invocation);

         uint32_t triangle_id1 = shuffle(triangle.triangle_id, merge_invocation);

         if (load_subgroup_invocation() == target_invocation) {
            nir_global struct vk_ir_triangle_node_quad *quad = vk_ir_triangle_node_get_quad_ref(triangle_ptr);
            quad->coords[0] = v3.x;
            quad->coords[1] = v3.y;
            quad->coords[2] = v3.z;

            bounds.min = op_fmin(bounds.min, v3);
            bounds.max = op_fmax(bounds.max, v3);
            triangle_ptr->base.aabb = bounds;

            triangle_id1 |= shared_edges << 28;

            quad->triangle_id = triangle_id1;

            break;
         }
         if (load_subgroup_invocation() == merge_invocation) {
            id = VK_BVH_INVALID_NODE;
            break;
         }
      }

      if (VK_TEST_BUILD_FLAG_64BIT_KEYS)
         key64_id->id = id;
      else
         key32_id->id = id;
   }

   uint32_t dst_id_count = ballot_bit_count_reduce((unsigned4)ballot(id != VK_BVH_INVALID_NODE));

   barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_AVAILABLE | NIR_MEMORY_MAKE_VISIBLE, nir_var_mem_shared);

   if (elect())
      deref_atomic(&shared_aggregate_sum, dst_id_count, 0, nir_atomic_op_iadd);
   barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_AVAILABLE | NIR_MEMORY_MAKE_VISIBLE, nir_var_mem_shared);

   if (local_invocation_id.x == 0) {
      unsigned3 workgroup_id = load_workgroup_id();
      uint32_t partition_index = workgroup_id.x;
      vk_prefix_scan_partition part;
      part.aggregate = shared_aggregate_sum;
      part.inclusive_sum = partition_index == 0 ? shared_aggregate_sum : 0xffffffff;
      args.prefix_scan_partitions[partition_index] = part;
   }
}
