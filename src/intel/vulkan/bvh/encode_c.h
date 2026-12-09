/* Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#ifndef ANV_BVH_ENCODE_H
#define ANV_BVH_ENCODE_H

#include "anv_bvh_helpers_c.h"

#define ULP 1.1920928955078125e-7f

/* An offset in 64B blocks from args.output_bvh that points to output of
 * encoded nodes. Can be a leaf or internal node.
 */
#define BLOCK uint32_t
#define BLOCK_OFFSET(block) ((nir_global void *)args.output_bvh + ANV_RT_BLOCK_SIZE * block)

uint32_t
get_instance_flag(uint32_t src)
{
   return ((src >> 24) & 0xff);
}

vk_aabb
conservative_aabb(vk_aabb input_aabb)
{
   vk_aabb out_aabb;

   float3 reduce_value = op_fmax(op_fabs(input_aabb.min), op_fabs(input_aabb.max));
   float err = ULP * op_fmax(reduce_value.x, op_fmax(reduce_value.y, reduce_value.z));

   out_aabb.min = input_aabb.min - (float3)err;
   out_aabb.max = input_aabb.max + (float3)err;

   return out_aabb;
}

void
aabb_extend(vk_aabb *v1, vk_aabb v2)
{
   v1->min = op_fmin(v1->min, v2.min);
   v1->max = op_fmax(v1->max, v2.max);
}

float3
aabb_size(vk_aabb input_aabb)
{
   return input_aabb.max - input_aabb.min;
}

void
anv_encode_quad(nir_global void *dst_addr, struct vk_ir_triangle_node src, struct vk_ir_triangle_node_quad quad)
{
   nir_global struct anv_quad_leaf_node *quad_leaf = (struct anv_quad_leaf_node *)(dst_addr);

   uint32_t geometry_id_and_flags = src.geometry_id_and_flags & 0xffffff;

   /* sub-type (4-bit) encoded on 24-bit index */
   geometry_id_and_flags |= (ANV_SUB_TYPE_QUAD & 0xF) << 24;

   if ((src.geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0) {
      /* Geometry opqaue (1-bit) is encoded on 30-bit index */
      geometry_id_and_flags |= (ANV_GEOMETRY_FLAG_OPAQUE << 30);
   }

   quad_leaf->leaf_desc.geometry_id_and_flags = geometry_id_and_flags;

   /* shaderIndex is typically set to match geomIndex Geom mask is default
    * to 0xFF
    */
   quad_leaf->leaf_desc.shader_index_and_geom_mask = 0xFF000000 | (geometry_id_and_flags & 0xffffff);

   /* tri0 and tri1, according to the mesa BVH IR.
    * Because the order of the triangles may be different
    * in ANV's encoding, we must delineate the IR shared edges
    * from ANV's shared edges. */
   const uint32_t tri0_shared_edge = (quad.triangle_id >> 28) & 0x3;
   const uint32_t tri1_shared_edge = quad.triangle_id >> 30;

   const uint32_t id0 = src.triangle_id;
   const uint32_t id1 = quad.triangle_id & 0x0fffffff;

   /* Vertices 0, 1, and 2 implicity correspond to those of Intel's
    * triangle0. The IR represents this data in the same way, so it can be
    * used as-is.
    */
   quad_leaf->v[0] = src.coords[0];
   quad_leaf->v[1] = src.coords[1];
   quad_leaf->v[2] = src.coords[2];
   quad_leaf->v1 = quad.coords;

   bool swapped = false;
   uint32_t delta16 = 0;

   if (id1 >= id0) {
      delta16 = id1 - id0;
      quad_leaf->prim_index0 = id0;
   } else {
      /* Swap triangles, triangle 1 becomes triangle 0. */
      swapped = true;
      delta16 = id0 - id1;
      quad_leaf->prim_index0 = id1;

      /* Vertices 0, 1, and 2, part of Intel's triangle 0 now correspond to the
       * IR's triangle1. As such, we match up their shared edge.
       */
      quad_leaf->v[(tri1_shared_edge + 1u) % 3u] = src.coords[(tri0_shared_edge + 0u) % 3u];
      quad_leaf->v[(tri1_shared_edge + 3u) % 3u] = src.coords[(tri0_shared_edge + 1u) % 3u];
      /* Remaining vertex of ANV's tri0 will be the IR's vertex 3, the vertex
       * unique to the IR's tri1.
       */
      quad_leaf->v[(tri1_shared_edge + 2u) % 3u] = quad.coords;
      /* Remaining vertex of whatever the IR's triangle0 is. */
      quad_leaf->v1 = src.coords[(tri0_shared_edge + 2u) % 3u];
   }

   uint32_t tri1_swapped_shared_edge = swapped ? tri0_shared_edge : tri1_shared_edge;
   uint32_t tri0_swapped_shared_edge = swapped ? tri1_shared_edge : tri0_shared_edge;

   uint32_t j[3];
   /* Match up indexes of shared edge between tri0 and tri1. */
   j[tri1_swapped_shared_edge] = (tri0_swapped_shared_edge + 1u) % 3u;
   j[(tri1_swapped_shared_edge + 1u) % 3u] = (tri0_swapped_shared_edge + 0u) % 3u;
   /* At least one vertex in triangle1 must be 3, or else it'd just be the same
    * triangle as triangle0.
    */
   j[(tri1_swapped_shared_edge + 2u) % 3u] = 3;

   uint32_t vertex_bits = (j[0] << 16) | (j[1] << 18) | (j[2] << 20);
   quad_leaf->prim_index1_delta = (1u << 22) | vertex_bits | (delta16 & 0xffff);
}

void
anv_encode_triangle(nir_global void *dst_addr, struct vk_ir_triangle_node src)
{
   nir_global struct anv_quad_leaf_node *dst = (struct anv_quad_leaf_node *)(dst_addr);

   uint32_t geometry_id_and_flags = 0;
   geometry_id_and_flags |= (src.geometry_id_and_flags & 0xffffff);
   /* Geometry opqaue (1-bit) is encoded on 30-bit index */
   geometry_id_and_flags |= ((uint32_t)(bool)(src.geometry_id_and_flags & VK_GEOMETRY_OPAQUE)) << 30;

   /* Disable the second triangle */
   uint32_t prim_index1_delta = 0;
   /* For now, blockIncr are all 1, so every quad leaf has its "last" bit set. */
   prim_index1_delta |= (1 << 22);

   struct anv_prim_leaf_desc desc = { 0, 0 };
   desc.geometry_id_and_flags = geometry_id_and_flags;
   /* shaderIndex is typically set to match geomIndex Geom mask is default to
    * 0xFF
    */
   desc.shader_index_and_geom_mask = (0xFF000000 | (geometry_id_and_flags & 0xffffff));

   dst->prim_index1_delta = prim_index1_delta;
   dst->prim_index0 = src.triangle_id;
   dst->leaf_desc = desc;
   /* Setup single triangle */
   dst->v = src.coords;
}

void
anv_encode_aabb(nir_global void *dst_addr, vk_ir_aabb_node src)
{
   nir_global struct anv_procedural_leaf_node *dst = (struct anv_procedural_leaf_node *)dst_addr;

   uint32_t geometry_id_and_flags = 0;
   geometry_id_and_flags |= src.geometry_id_and_flags & 0xffffff;
   /* Geometry opqaue (1-bit) is encoded on 30-bit index */
   geometry_id_and_flags |= ((uint32_t)(bool)(src.geometry_id_and_flags & VK_GEOMETRY_OPAQUE)) << 30;

   struct anv_prim_leaf_desc desc = { 0, 0 };
   desc.geometry_id_and_flags = geometry_id_and_flags;
   /* shaderIndex is typically set to match geomIndex Geom mask is default to
    * 0xFF
    */
   desc.shader_index_and_geom_mask = (0xFF000000 | (geometry_id_and_flags & 0xffffff));

   /* num primitives = 1 */
   uint32_t dw1 = 1;
   /* "last" has only 1 bit, and it is set. */
   dw1 |= (1 << 31);

   dst->leaf_desc = desc;
   dst->DW1 = dw1;
   dst->primIndex[0] = src.primitive_id;
}

void
anv_encode_instance(nir_global void *dst_addr, struct vk_ir_instance_node src)
{
   nir_global struct anv_instance_leaf *dst = (struct anv_instance_leaf *)dst_addr;
   nir_global struct anv_accel_struct_header *blas_header = (struct anv_accel_struct_header *)src.base_ptr;
   uint64_t start_node_ptr = (uint64_t)src.base_ptr + ANV_RT_BVH_HEADER_SIZE;
   uint32_t instance_flags = get_instance_flag(src.sbt_offset_and_flags);

   /* An all-opaque BLAS can be treated as opaque for this instance. Keep
    * explicit instance opacity overrides unchanged.
    */
   if ((instance_flags & (ANV_INSTANCE_FLAG_FORCE_OPAQUE |
                          ANV_INSTANCE_FLAG_FORCE_NON_OPAQUE)) == 0 &&
       src.root_flags == VK_BVH_BOX_FLAG_ONLY_OPAQUE) {
      instance_flags |= ANV_INSTANCE_FLAG_FORCE_OPAQUE;
   }

#if GFX_VERx10 >= 300
   dst->part0.QW_startNodePtr = start_node_ptr;
   uint32_t instance_contribution_and_geom_mask = 0;
   instance_contribution_and_geom_mask |= src.sbt_offset_and_flags & 0xffffff;
   instance_contribution_and_geom_mask |= (src.custom_instance_and_mask & 0xff000000);
   dst->part0.DW0 = instance_contribution_and_geom_mask;

   uint32_t inst_flags_and_the_rest = 0;
   inst_flags_and_the_rest |= instance_flags;
   inst_flags_and_the_rest |=
      ((instance_flags & ANV_INSTANCE_FLAG_FORCE_OPAQUE) != 0 ?
       ANV_GEOMETRY_FLAG_OPAQUE : 0) << 30;

   dst->part0.DW1 = inst_flags_and_the_rest;
#else
   uint32_t shader_index_and_geom_mask = 0;
   shader_index_and_geom_mask |= (src.custom_instance_and_mask & 0xff000000);
   dst->part0.DW0 = shader_index_and_geom_mask;

   uint32_t instance_contribution_and_geom_flags = 0;
   instance_contribution_and_geom_flags |= src.sbt_offset_and_flags & 0xffffff;
   instance_contribution_and_geom_flags |=
      ((instance_flags & ANV_INSTANCE_FLAG_FORCE_OPAQUE) != 0 ?
      ANV_GEOMETRY_FLAG_OPAQUE : 0) << 30;
   dst->part0.DW1 = instance_contribution_and_geom_flags;

   dst->part0.QW_startNodePtr =
      (start_node_ptr & ((1ul << 48) - 1)) |
      ((uint64_t)instance_flags << 48ul);
#endif

   mat4 transform = mat3x4_to_mat4(src.otw_matrix);

   mat4 inv_transform = transpose_mat4(invert_mat4(transpose_mat4(transform)));
   mat3x4 wto_matrix = mat4_to_mat3x4(inv_transform);
   mat3x4 otw_matrix = mat4_to_mat3x4(transform);

   /* Arrange WTO transformation matrix in column-major order */
   dst->part0.world2obj_vx_x = wto_matrix[0][0];
   dst->part0.world2obj_vx_y = wto_matrix[0][1];
   dst->part0.world2obj_vx_z = wto_matrix[0][2];
   dst->part0.obj2world_p_x =  otw_matrix[3][0];

   dst->part0.world2obj_vy_x = wto_matrix[1][0];
   dst->part0.world2obj_vy_y = wto_matrix[1][1];
   dst->part0.world2obj_vy_z = wto_matrix[1][2];
   dst->part0.obj2world_p_y =  otw_matrix[3][1];

   dst->part0.world2obj_vz_x = wto_matrix[2][0];
   dst->part0.world2obj_vz_y = wto_matrix[2][1];
   dst->part0.world2obj_vz_z = wto_matrix[2][2];
   dst->part0.obj2world_p_z =  otw_matrix[3][2];

   /* Arrange OTW transformation matrix in column-major order */
   dst->part1.obj2world_vx_x = otw_matrix[0][0];
   dst->part1.obj2world_vx_y = otw_matrix[0][1];
   dst->part1.obj2world_vx_z = otw_matrix[0][2];
   dst->part1.world2obj_p_x =  wto_matrix[3][0];

   dst->part1.obj2world_vy_x = otw_matrix[1][0];
   dst->part1.obj2world_vy_y = otw_matrix[1][1];
   dst->part1.obj2world_vy_z = otw_matrix[1][2];
   dst->part1.world2obj_p_y =  wto_matrix[3][1];

   dst->part1.obj2world_vz_x = otw_matrix[2][0];
   dst->part1.obj2world_vz_y = otw_matrix[2][1];
   dst->part1.obj2world_vz_z = otw_matrix[2][2];
   dst->part1.world2obj_p_z =  wto_matrix[3][2];

   dst->part1.bvh_ptr = src.base_ptr;
   dst->part1.instance_index = src.instance_id;
   dst->part1.instance_id = src.custom_instance_and_mask & 0xffffff;
}

#endif
