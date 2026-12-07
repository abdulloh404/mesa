/*
 * Copyright © 2022 Natalie Vock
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
#define VK_USED_BUILD_FLAGS RADV_ENCODE_BUILD_FLAGS
#include "c_bvh_helpers.h"
#include "encode_c.h"

__attribute__((__preserve_fp_inf));
__attribute__((__preserve_fp_nan));

nir_push_const struct encode_args args;

void
set_parent(uint32_t child, uint32_t parent)
{
   uint64_t addr = (uint64_t)args.output_bvh - child / 8 * 4 - 4;
   *(nir_global uint32_t *)addr = parent;
}

radv_aabb16
radv_aabb_f32_to_f16(vk_aabb aabb)
{
   radv_aabb16 aabb16 = {
      .min = op_f2f16_rd(aabb.min),
      .max = op_f2f16_ru(aabb.max),
   };
   return aabb16;
}

vk_aabb
radv_aabb_f16_to_f32(radv_aabb16 aabb16)
{
   vk_aabb aabb = {
      .min = (float3)aabb16.min,
      .max = (float3)aabb16.max,
   };
   return aabb;
}

__attribute__((__compute_entry)) void
main()
{
   unsigned3 num_workgroups = load_num_workgroups();
   unsigned3 invocation_id = load_global_invocation_id();

   /* Encode leaf nodes. */
   uint32_t dst_leaf_offset = id_to_offset(RADV_BVH_ROOT_NODE) + (uint32_t)sizeof(struct radv_bvh_box32_node);

   uint32_t ir_leaf_node_size = vk_ir_node_size(args.geometry_type);
   uint32_t output_leaf_node_size;
   if (invocation_id.x < args.leaf_node_count) {
      switch (args.geometry_type) {
      case VK_GEOMETRY_TYPE_TRIANGLES_KHR: {
         nir_global struct vk_ir_triangle_node *ir_leaves = (struct vk_ir_triangle_node *)args.intermediate_bvh;
         nir_global struct radv_bvh_triangle_node *out_leaves =
            (struct radv_bvh_triangle_node *)(args.output_bvh + dst_leaf_offset);

         output_leaf_node_size = (uint32_t)sizeof(struct radv_bvh_triangle_node);

         struct vk_ir_triangle_node src_node = ir_leaves[invocation_id.x];
         radv_encode_triangle_gfx10_3(&out_leaves[invocation_id.x], &src_node);

         break;
      }
      case VK_GEOMETRY_TYPE_AABBS_KHR: {
         nir_global struct vk_ir_aabb_node *ir_leaves = (struct vk_ir_aabb_node *)args.intermediate_bvh;
         nir_global struct radv_bvh_aabb_node *out_leaves =
            (struct radv_bvh_aabb_node *)(args.output_bvh + dst_leaf_offset);

         output_leaf_node_size = (uint32_t)sizeof(struct radv_bvh_aabb_node);

         vk_ir_aabb_node src_node = ir_leaves[invocation_id.x];
         radv_encode_aabb_gfx10_3(&out_leaves[invocation_id.x], &src_node);

         break;
      }
      default:
         /* instances */
         output_leaf_node_size = (uint32_t)sizeof(struct radv_bvh_instance_node);
         /* Instance nodes have to be emitted inside the loop since encoding them
          * loads an address from the IR node which is uninitialized for inactive nodes.
          */
         break;
      }
   }

   if (invocation_id.x >= args.header->ir_internal_node_count)
      return;

   /* Encode internal nodes. Revert the order so we start at the root */
   uint32_t global_id = args.header->ir_internal_node_count - 1 - invocation_id.x;

   uint32_t intermediate_leaf_nodes_size = args.leaf_node_count * ir_leaf_node_size;
   uint32_t dst_internal_offset = dst_leaf_offset + args.leaf_node_count * output_leaf_node_size;

   nir_global struct vk_ir_box_node *intermediate_internal_nodes =
      (struct vk_ir_box_node *)(args.intermediate_bvh + intermediate_leaf_nodes_size);
   struct vk_ir_box_node src = intermediate_internal_nodes[global_id];

   bool is_root_node = global_id == args.header->ir_internal_node_count - 1;

   for (;;) {
      /* Make changes to the current node's BVH offset value visible. */
      barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
              nir_var_mem_global);

      uint32_t node_id =
         is_root_node ? (uint32_t)RADV_BVH_ROOT_NODE : intermediate_internal_nodes[global_id].bvh_offset;
      if (node_id == VK_UNKNOWN_BVH_OFFSET)
         continue;

      if (node_id == VK_NULL_BVH_OFFSET)
         break;

      uint32_t flags = 0;

      uint32_t found_child_count = 0;
      uint32_t children[4] = {RADV_BVH_INVALID_NODE, RADV_BVH_INVALID_NODE, RADV_BVH_INVALID_NODE,
                              RADV_BVH_INVALID_NODE};

      for (uint32_t i = 0; i < 2; ++i)
         if (src.children[i] != RADV_BVH_INVALID_NODE)
            children[found_child_count++] = src.children[i];

      while (found_child_count < 4) {
         int32_t collapsed_child_index = -1;
         float largest_surface_area = -INFINITY;

         for (int32_t i = 0; i < (int32_t)found_child_count; ++i) {
            if (ir_id_to_type(children[i]) != vk_ir_node_internal)
               continue;

            nir_global struct vk_ir_node *child_node =
               (struct vk_ir_node *)(args.intermediate_bvh + ir_id_to_offset(children[i]));
            vk_aabb bounds = child_node->aabb;

            float surface_area = aabb_half_surface_area(bounds);
            if (surface_area > largest_surface_area || collapsed_child_index == -1) {
               largest_surface_area = surface_area;
               collapsed_child_index = i;
            }
         }

         if (collapsed_child_index != -1) {
            nir_global struct vk_ir_box_node *child_node =
               (struct vk_ir_box_node *)(args.intermediate_bvh + ir_id_to_offset(children[collapsed_child_index]));
            uint32_t grandchildren[2] = child_node->children;
            uint32_t valid_grandchild_count = 0;

            if (grandchildren[1] != RADV_BVH_INVALID_NODE)
               ++valid_grandchild_count;

            if (grandchildren[0] != RADV_BVH_INVALID_NODE)
               ++valid_grandchild_count;
            else
               grandchildren[0] = grandchildren[1];

            if (valid_grandchild_count > 1)
               children[found_child_count++] = grandchildren[1];

            if (valid_grandchild_count > 0)
               children[collapsed_child_index] = grandchildren[0];
            else {
               found_child_count--;
               children[collapsed_child_index] = children[found_child_count];
            }

            child_node->bvh_offset = VK_NULL_BVH_OFFSET;
         } else
            break;
      }

      nir_global void *dst_node = args.output_bvh + id_to_offset(node_id);
      nir_global struct radv_bvh_box16_node *dst_node_f16 = (struct radv_bvh_box16_node *)dst_node;
      nir_global struct radv_bvh_box32_node *dst_node_f32 = (struct radv_bvh_box32_node *)dst_node;
      bool is_box16 = RADV_TEST_BUILD_FLAG_USE_BOX16 && id_to_type(node_id) == radv_bvh_node_box16;

      for (uint32_t i = 0; i < found_child_count; ++i) {
         uint32_t type = ir_id_to_type(children[i]);
         uint32_t offset = ir_id_to_offset(children[i]);
         uint32_t child_node_id;

         nir_global struct vk_ir_node *child_node = (struct vk_ir_node *)(args.intermediate_bvh + offset);
         vk_aabb child_aabb = child_node->aabb;

         if (type == vk_ir_node_internal) {
            radv_aabb16 child_aabb16 = radv_aabb_f32_to_f16(child_aabb);
            float surface_area_f16 = aabb_half_surface_area(radv_aabb_f16_to_f32(child_aabb16));
            float surface_area_f32 = aabb_half_surface_area(child_aabb);
            bool child_use_f16 = RADV_TEST_BUILD_FLAG_USE_BOX16 && surface_area_f16 < surface_area_f32 * 1.5f;

            uint32_t dst_offset = deref_atomic(&args.header->dst_node_offset,
                                               child_use_f16 ? (uint32_t)sizeof(struct radv_bvh_box16_node)
                                                             : (uint32_t)sizeof(struct radv_bvh_box32_node),
                                               ACCESS_COHERENT, nir_atomic_op_iadd);
            child_node_id = pack_node_id(dst_offset, child_use_f16 ? radv_bvh_node_box16 : radv_bvh_node_box32);

            nir_global struct vk_ir_box_node *child_node = (struct vk_ir_box_node *)(args.intermediate_bvh + offset);
            child_node->bvh_offset = child_node_id;
            flags |= (child_node->flags & 0x3) << i * 8;
         } else {
            uint32_t child_index = offset / ir_leaf_node_size;
            uint32_t dst_offset = dst_leaf_offset + child_index * output_leaf_node_size;

            if (type == vk_ir_node_instance) {
               struct vk_ir_instance_node src_node =
                  *(nir_global struct vk_ir_instance_node *)(args.intermediate_bvh + offset);
               nir_global struct radv_bvh_instance_node *dst_node =
                  (nir_global struct radv_bvh_instance_node *)(args.output_bvh + dst_offset);
               radv_encode_instance_gfx10_3(dst_node, &src_node);
               flags |= (src_node.root_flags & 0x3) << i * 8;
            } else {
               uint32_t child_flags = fetch_child_flags(args.intermediate_bvh, children[i]);
               flags |= (child_flags & 0x3) << i * 8;
            }

            child_node_id = pack_node_id(dst_offset, ir_type_to_bvh_type(type));
         }

         if (is_box16) {
            dst_node_f16->coords[i] = radv_aabb_f32_to_f16(child_aabb);
         } else {
            /* On gfx11, infinities in AABB coords can cause garbage child nodes to be
             * returned by box intersection tests with non-default box sorting modes.
             * Subtract 1 from the integer representation of inf/-inf to turn it into
             * the maximum/minimum representable floating-point value as a workaround.
             */
            if (RADV_TEST_BUILD_FLAG_NO_INFS) {
               for (uint32_t i = 0; i < 3; ++i) {
                  if (child_aabb.min[i] == INFINITY)
                     child_aabb.min[i] = __bitcast_float(__bitcast_uint(child_aabb.min[i]) - 1);
                  if (child_aabb.max[i] == INFINITY)
                     child_aabb.max[i] = __bitcast_float(__bitcast_uint(child_aabb.max[i]) - 1);
               }
            }

            dst_node_f32->coords[i] = child_aabb;
         }

         children[i] = child_node_id;
         set_parent(child_node_id, node_id);
      }

      if (is_box16) {
         radv_aabb16 null_aabb;
         null_aabb.min = {NAN_F16, NAN_F16, NAN_F16};
         null_aabb.max = {NAN_F16, NAN_F16, NAN_F16};
         for (uint32_t i = found_child_count; i < 4; ++i)
            dst_node_f16->coords[i] = null_aabb;
      } else {
         for (uint32_t i = found_child_count; i < 4; ++i) {
            dst_node_f32->coords[i].min = {NAN, NAN, NAN};
            dst_node_f32->coords[i].max = {NAN, NAN, NAN};
         }
      }

      /* Make changes to the children's BVH offset value available to the other invocations. */
      barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_AVAILABLE | NIR_MEMORY_MAKE_VISIBLE,
              nir_var_mem_global);

      if (is_box16) {
         dst_node_f16->children = children;
      } else {
         dst_node_f32->children = children;

         if (VK_TEST_BUILD_FLAG_PROPAGATE_CULL_FLAGS)
            dst_node_f32->flags = flags;
      }

      break;
   }

   if (is_root_node) {
      vk_aabb aabb = src.base.aabb;
      if (args.header->active_leaf_count == 0)
         aabb = {NAN, NAN};

      nir_global struct radv_accel_struct_header *header =
         (struct radv_accel_struct_header *)(args.output_bvh - args.output_bvh_offset);
      header->bvh_offset = args.output_bvh_offset;
      header->root_flags = src.flags;
      header->aabb = aabb;

      set_parent(RADV_BVH_ROOT_NODE, RADV_BVH_INVALID_NODE);
   }
}
