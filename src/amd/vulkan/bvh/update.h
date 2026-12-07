/*
 * Copyright © 2022 Konstantin Seurer
 * Copyright © 2025 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_BVH_UPDATE_H
#define RADV_BVH_UPDATE_H

#include "encode_c.h"

void
radv_get_triangle(struct vk_aabb *bounds, struct vk_ir_triangle_node *node, vk_bvh_geometry_data geom_data,
                  uint32_t primitive_index)
{
   triangle_indices indices =
      load_indices((nir_global void *)geom_data.indices, geom_data.index_format, primitive_index);

   triangle_vertices vertices =
      load_vertices((nir_global void *)geom_data.data, indices, geom_data.vertex_format, geom_data.stride);

   nir_global float *transform_ptr = (float *)geom_data.transform;

   if (transform_ptr) {
      mat4 transform = {
         {1.0f, 0.0f, 0.0f, 0.0f},
         {0.0f, 1.0f, 0.0f, 0.0f},
         {0.0f, 0.0f, 1.0f, 0.0f},
         {0.0f, 0.0f, 0.0f, 1.0f},
      };

      for (uint32_t col = 0; col < 4; col++)
         for (uint32_t row = 0; row < 3; row++)
            transform[row][col] = transform_ptr[col + row * 4];

      for (uint32_t i = 0; i < 3; i++)
         vertices.vertex[i] = mult_mat4_vec4(transform, vertices.vertex[i]);
   }

   for (uint32_t coord = 0; coord < 3; coord++) {
      for (uint32_t comp = 0; comp < 3; comp++) {
         node->coords[coord][comp] = vertices.vertex[coord][comp];
         bounds->min[comp] = op_fmin(bounds->min[comp], vertices.vertex[coord][comp]);
         bounds->max[comp] = op_fmax(bounds->max[comp], vertices.vertex[coord][comp]);
      }
   }

   node->triangle_id = primitive_index;
   node->geometry_id_and_flags = geom_data.geometry_id;
}

void
radv_build_triangle_single(struct vk_aabb *bounds, void *dst_ptr, vk_bvh_geometry_data geom_data, uint32_t global_id,
                           bool gfx12)
{
   bounds->min = (float3)(INFINITY);
   bounds->max = (float3)(-INFINITY);

   vk_ir_triangle_node node;
   radv_get_triangle(bounds, &node, geom_data, global_id);

   if (gfx12)
      radv_encode_triangle_single_gfx12(dst_ptr, node);
   else
      radv_encode_triangle_gfx10_3((nir_global struct radv_bvh_triangle_node *)dst_ptr, &node);
}

void
radv_build_triangle_pair(struct vk_aabb *bounds, void *dst_ptr, vk_bvh_geometry_data geom_data,
                         uint32_t primitive_index, vk_bvh_geometry_data second_geom_data,
                         uint32_t second_primitive_index)
{
   bounds->min = (float3)(INFINITY);
   bounds->max = (float3)(-INFINITY);

   vk_ir_triangle_node node;
   radv_get_triangle(bounds, &node, geom_data, primitive_index);

   vk_ir_triangle_node second_node;
   radv_get_triangle(bounds, &second_node, second_geom_data, second_primitive_index);

   radv_encode_triangle_pair_gfx12(dst_ptr, node, second_node);
}

void
radv_build_aabb(struct vk_aabb *bounds, float *src_ptr, void *dst_ptr, uint32_t geometry_id, uint32_t global_id,
                bool gfx12)
{
   for (uint32_t vec = 0; vec < 2; vec++)
      for (uint32_t comp = 0; comp < 3; comp++) {
         float coord = src_ptr[comp + vec * 3];

         if (vec == 0)
            bounds->min[comp] = coord;
         else
            bounds->max[comp] = coord;
      }

   vk_ir_aabb_node node;
   node.base.aabb = *bounds;
   node.primitive_id = global_id;
   node.geometry_id_and_flags = geometry_id;

   if (gfx12)
      radv_encode_aabb_gfx12(dst_ptr, node);
   else
      radv_encode_aabb_gfx10_3((nir_global struct radv_bvh_aabb_node *)dst_ptr, &node);
}

#endif
