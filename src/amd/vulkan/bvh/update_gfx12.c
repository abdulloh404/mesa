/*
 * Copyright © 2025 Valve Corporation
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
#define VK_USED_BUILD_FLAGS RADV_UPDATE_GFX12_BUILD_FLAGS
#include "c_bvh_helpers.h"
#include "invocation_cluster_c.h"
#include "update.h"

nir_push_const struct update_gfx12_args args;

__attribute__((__preserve_fp_inf));
__attribute__((__preserve_fp_nan));

__attribute__((__compute_entry)) void
main()
{
   unsigned3 global_invocation_id = load_global_invocation_id();
   uint32_t bvh_offset = args.src->base.bvh_offset;

   nir_global void *src_bvh = (nir_global void *)args.src + bvh_offset;
   nir_global void *dst_bvh = (nir_global void *)args.dst + bvh_offset;

   uint32_t leaf_node_size = sizeof(struct radv_gfx12_primitive_node);
   uint32_t first_leaf_offset = id_to_offset(RADV_BVH_ROOT_NODE) + sizeof(struct radv_gfx12_box_node);
   uint32_t internal_nodes_offset = first_leaf_offset + args.leaf_node_count * leaf_node_size;

   uint32_t node_count = args.src->update_dispatch_size[0] / 8;
   uint32_t node_index = node_count - 1 - global_invocation_id.x / 8;

   bool is_root_node = node_index == 0;

   /* Each invocation cluster updates one internal node. */
   struct radv_invocation_cluster cluster;
   radv_invocation_cluster_init(&cluster, 8);

   uint32_t node_offset = internal_nodes_offset + sizeof(struct radv_gfx12_box_node) * (node_index - 1);
   if (is_root_node)
      node_offset = id_to_offset(RADV_BVH_ROOT_NODE);

   struct radv_gfx12_box_node src_node = *(nir_global struct radv_gfx12_box_node *)((uint64_t)src_bvh + node_offset);
   nir_global struct radv_gfx12_box_node *dst_node = (struct radv_gfx12_box_node *)((uint64_t)dst_bvh + node_offset);

   uint32_t valid_child_count_minus_one = src_node.child_count_exponents >> 28;

   radv_gfx12_box_child child = src_node.children[cluster.invocation_index];
   uint32_t child_type = child.node_type;

   bool is_leaf_or_invalid = child_type == radv_bvh_node_triangle;
   bool is_valid = cluster.invocation_index <= valid_child_count_minus_one && valid_child_count_minus_one != 0xf;
   bool is_leaf = is_leaf_or_invalid && is_valid;

   uint32_t child_offset;
   if (is_leaf_or_invalid) {
      child_offset = id_to_offset(src_node.primitive_base_id);
      uint32_t child_index = op_bit_count(radv_ballot(&cluster, true) & ((1u << cluster.invocation_index) - 1));
      child_offset += leaf_node_size * child_index;
   } else {
      child_offset = id_to_offset(src_node.internal_base_id);
      uint32_t child_index = op_bit_count(radv_ballot(&cluster, true) & ((1u << cluster.invocation_index) - 1));
      child_offset += sizeof(struct radv_gfx12_box_node) * child_index;
   }

   struct vk_aabb bounds;
   bounds.min = (vec3)(INFINITY);
   bounds.max = (vec3)(-INFINITY);
   if (is_leaf) {
      struct radv_gfx12_primitive_node src_leaf_node =
         *(nir_global struct radv_gfx12_primitive_node *)(src_bvh + child_offset);

      uint32_t geometry_index = 0;
      if (!RADV_TEST_BUILD_FLAG_UPDATE_SINGLE_GEOMETRY) {
         geometry_index =
            src_leaf_node.dwords[RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET / 4 - 1] >> 4;
      }

      struct vk_bvh_geometry_data geom_data = args.geom_data0;
      if (!RADV_TEST_BUILD_FLAG_UPDATE_SINGLE_GEOMETRY)
         geom_data = args.geom_data[geometry_index];

      uint32_t primitive_index =
         src_leaf_node.dwords[RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET / 4] & 0xfffffff;

      bool is_pair = false;
      if (geom_data.geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR) {
         uint32_t pair_desc = src_leaf_node.dwords[31] >> (32u - RADV_GFX12_PRIMITIVE_NODE_PAIR_DESC_SIZE);
         is_pair = (pair_desc & (0xfffu << 3)) != 0;
      }

      nir_global void *dst_leaf_node = dst_bvh + child_offset;

      if (is_pair) {
         uint32_t second_geometry_index = 0;
         if (!RADV_TEST_BUILD_FLAG_UPDATE_SINGLE_GEOMETRY) {
            second_geometry_index =
               (src_leaf_node.dwords[RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET / 4 - 1] & 0xf) << 24;
            second_geometry_index |=
               src_leaf_node.dwords[RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET / 4 - 2] >> 8;
         }

         struct vk_bvh_geometry_data second_geom_data = args.geom_data0;
         if (!RADV_TEST_BUILD_FLAG_UPDATE_SINGLE_GEOMETRY)
            second_geom_data = args.geom_data[second_geometry_index];

         uint32_t second_primitive_index =
            src_leaf_node.dwords[RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET / 4] >> 28;
         second_primitive_index |=
            (src_leaf_node.dwords[RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET / 4 + 1] & 0xffffff) << 4;

         radv_build_triangle_pair(&bounds, dst_leaf_node, geom_data, primitive_index, second_geom_data,
                                  second_primitive_index);
      } else {
         if (geom_data.geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR) {
            radv_build_triangle_single(&bounds, dst_leaf_node, geom_data, primitive_index, true);
         } else {
            nir_global float *src_ptr = (nir_global float *)(geom_data.data + primitive_index * geom_data.stride);
            radv_build_aabb(&bounds, src_ptr, dst_leaf_node, geometry_index, primitive_index, true);
         }
      }
   }

   uint32_t child_index = (child_offset - internal_nodes_offset) / sizeof(struct radv_gfx12_box_node);

   bool is_ready = is_leaf_or_invalid;
   while (true) {
      if (!is_ready) {
         barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQUIRE | NIR_MEMORY_MAKE_VISIBLE, nir_var_mem_global);
         is_ready = args.internal_ready_count[child_index] != 0;
      }

      if (radv_ballot(&cluster, is_ready) != 0xff)
         continue;

      if (!is_leaf_or_invalid) {
         bounds = args.bounds[child_index];
      }

      struct vk_aabb total_bounds;
      total_bounds.min = reduce(bounds.min, nir_op_fmin, 8);
      total_bounds.max = reduce(bounds.max, nir_op_fmax, 8);

      if (cluster.invocation_index == 0) {
         if (is_root_node) {
            args.dst->base.aabb = total_bounds;
            radv_write_instance_filter_gfx12(args.dst, &cluster, total_bounds, bounds, valid_child_count_minus_one);
         } else {
            args.bounds[node_index - 1] = total_bounds;

            barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_RELEASE | NIR_MEMORY_MAKE_AVAILABLE, nir_var_mem_global);
            store_deref(&args.internal_ready_count[node_index - 1], 1u, 0x1, ACCESS_ATOMIC);
         }
      }

      struct radv_gfx12_box_node_encoder box_encoder;
      radv_gfx12_box_node_encoder_init(&box_encoder, total_bounds);

      if (cluster.invocation_index == 0) {
         if (!RADV_TEST_BUILD_FLAG_UPDATE_IN_PLACE) {
            dst_node->primitive_base_id = src_node.primitive_base_id;
            dst_node->internal_base_id = src_node.internal_base_id;
            dst_node->parent_id = src_node.parent_id;
         }
         dst_node->origin = total_bounds.min;
         dst_node->child_count_exponents =
            radv_gfx12_box_node_encoder_get_exponents_count(&box_encoder, valid_child_count_minus_one);
         if (!RADV_TEST_BUILD_FLAG_UPDATE_IN_PLACE)
            dst_node->obb_matrix_index = 0x7f;
      }

      if (is_valid) {
         struct radv_gfx12_box_child box_child = child;
         radv_gfx12_box_node_encoder_set_child_bounds(&box_encoder, &box_child, bounds);
         dst_node->children[cluster.invocation_index] = box_child;
      }

      if (!RADV_TEST_BUILD_FLAG_UPDATE_IN_PLACE && !is_valid) {
         struct radv_gfx12_box_child null_child = {
            .min_x = 0xfff,
            .min_y = 0xfff,
            .cull_flags = 0xf,
            .min_z = 0xfff,
         };
         dst_node->children[cluster.invocation_index] = null_child;
      }

      break;
   }
}
