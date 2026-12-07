/*
 * Copyright © 2023 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ctn_nir_intrinsics.h"

nir_constant struct {
   unsigned subgroup_size;
   unsigned bvh_bounds_offset;
   unsigned build_flags;
   unsigned root_flags_offset;
   unsigned morton_sort_wg_size;
   unsigned morton_sort_kvs_per_thread;
} spec_constants;

#include "bvh_defines.h"
#define VK_USED_BUILD_FLAGS RADV_UPDATE_BUILD_FLAGS
#include "c_bvh_helpers.h"
#include "update.h"

nir_push_const struct update_args args;

__attribute__((__preserve_fp_inf));

uint32_t
fetch_parent_node(void *bvh, uint32_t node)
{
   nir_global uint32_t *addr = (uint32_t *)((uint64_t)bvh - node / 8 * 4 - 4);
   return *addr;
}

__attribute__((__compute_entry)) void
main()
{
   unsigned3 global_invocation_id = load_global_invocation_id();
   uint32_t bvh_offset = args.src->bvh_offset;

   nir_global void *src_bvh = (void *)((uint64_t)args.src + bvh_offset);
   nir_global void *dst_bvh = (void *)((uint64_t)args.dst + bvh_offset);

   uint32_t leaf_node_size;
   if (args.geom_data.geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR)
      leaf_node_size = sizeof(struct radv_bvh_triangle_node);
   else if (args.geom_data.geometry_type == VK_GEOMETRY_TYPE_AABBS_KHR)
      leaf_node_size = sizeof(struct radv_bvh_aabb_node);
   else
      leaf_node_size = sizeof(struct radv_bvh_instance_node);

   uint32_t leaf_node_id = args.geom_data.first_id + global_invocation_id.x;
   uint32_t first_leaf_offset = id_to_offset(RADV_BVH_ROOT_NODE) + sizeof(struct radv_bvh_box32_node);

   uint32_t dst_offset = leaf_node_id * leaf_node_size + first_leaf_offset;
   nir_global void *dst_ptr = dst_bvh + dst_offset;
   uint32_t src_offset = global_invocation_id.x * args.geom_data.stride;

   vk_aabb bounds = { (vec3)0.0f, (vec3)0.0f };
   uint32_t node_type;
   if (args.geom_data.geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR) {
      radv_build_triangle_single(&bounds, dst_ptr, args.geom_data, global_invocation_id.x, false);
      node_type = radv_bvh_node_triangle;
   } else {
      nir_global float *src_ptr = (nir_global float *)(args.geom_data.data + src_offset);
      radv_build_aabb(&bounds, src_ptr, dst_ptr, args.geom_data.geometry_id, global_invocation_id.x, false);
      node_type = radv_bvh_node_aabb;
   }

   uint32_t node_id = pack_node_id(dst_offset, node_type);
   uint32_t parent_id = fetch_parent_node(src_bvh, node_id);
   uint32_t internal_nodes_offset = first_leaf_offset + args.leaf_node_count * leaf_node_size;
   while (parent_id != RADV_BVH_INVALID_NODE) {
      uint32_t offset = id_to_offset(parent_id);

      uint32_t parent_index = (offset - internal_nodes_offset) / sizeof(struct radv_bvh_box32_node) + 1;
      if (parent_id == RADV_BVH_ROOT_NODE)
         parent_index = 0;

      nir_global struct radv_bvh_box32_node *src_node = (struct radv_bvh_box32_node *)(src_bvh + offset);
      nir_global struct radv_bvh_box32_node *dst_node = (struct radv_bvh_box32_node *)(dst_bvh + offset);
      uint32_t children[4];
      for (uint32_t i = 0; i < 4; ++i)
         children[i] = src_node->children[i];

      uint32_t child_index = 0;
      if (node_id == children[1])
         child_index = 1;
      if (node_id == children[2])
         child_index = 2;
      if (node_id == children[3])
         child_index = 3;

      dst_node->coords[child_index] = bounds;

      /* Make accesses to internal nodes in dst_bvh available and visible */
      barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
              nir_var_mem_global);

      uint32_t valid_child_count = 0;
      for (uint32_t i = 0; i < 4; ++i) {
         if (children[i] == RADV_BVH_INVALID_NODE)
            break;
         ++valid_child_count;
      }

      /* Check if all children have been processed. As this is an atomic the last path coming from
       * a child will pass here, while earlier paths break.
       */
      uint32_t ready_child_count =
         deref_atomic(&args.internal_ready_count[parent_index], 1, ACCESS_COHERENT, nir_atomic_op_iadd);

      if (ready_child_count != valid_child_count - 1)
         break;

      if (!RADV_TEST_BUILD_FLAG_UPDATE_IN_PLACE) {
         for (uint32_t i = 0; i < 4; ++i)
            dst_node->children[i] = children[i];
         if (VK_TEST_BUILD_FLAG_PROPAGATE_CULL_FLAGS)
            dst_node->flags = src_node->flags;
      }

      bounds = { (float3)(INFINITY), (float3)(-INFINITY) };
      for (uint32_t i = 0; i < valid_child_count; ++i) {
         vk_aabb child_bounds = dst_node->coords[i];
         bounds.min = op_fmin(bounds.min, child_bounds.min);
         bounds.max = op_fmax(bounds.max, child_bounds.max);
      }

      if (parent_id == RADV_BVH_ROOT_NODE)
         args.dst->aabb = bounds;

      node_id = parent_id;
      parent_id = fetch_parent_node(src_bvh, node_id);
   }
}
