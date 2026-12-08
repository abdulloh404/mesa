/*
 * Copyright © 2022 Konstantin Seurer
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

#include "ctn_nir_intrinsics.h"

#include "vk_bvh_helpers_c.h"

__attribute__((__preserve_fp_inf));
__attribute__((__preserve_fp_nan));

nir_push_const struct leaf_args args;

bool
build_triangle(struct vk_aabb *bounds, nir_global struct vk_ir_triangle_node *node, vk_bvh_geometry_data geom_data, uint32_t global_id)
{
   bool is_valid = true;
   triangle_indices indices =
      load_indices((nir_global void *)geom_data.indices, geom_data.index_format, global_id);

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

   /* An inactive triangle is one for which the first (X) component of any vertex is NaN. If any
    * other vertex component is NaN, and the first is not, the behavior is undefined. We treat those
    * undefined cases as inactive to filter out NaNs. If the vertex format does not have a NaN
    * representation, then all triangles are considered active.
    */
   if (vertices.vertex[0] != vertices.vertex[0]) {
      if (!VK_TEST_BUILD_FLAG_ALWAYS_ACTIVE)
         return false;

      is_valid = false;
      vertices.vertex[0] = (float4)0.0f;
      vertices.vertex[1] = (float4)0.0f;
      vertices.vertex[2] = (float4)0.0f;
   }

   bounds->min = INFINITY;
   bounds->max = -INFINITY;

   for (uint32_t coord = 0; coord < 3; coord++) {
      for (uint32_t comp = 0; comp < 3; comp++) {
         node->coords[coord][comp] = vertices.vertex[coord][comp];
      }
      bounds->min = op_fmin(bounds->min, vertices.vertex[coord].xyz);
      bounds->max = op_fmax(bounds->max, vertices.vertex[coord].xyz);
   }

   node->base.aabb = *bounds;
   node->triangle_id = global_id;
   node->geometry_id_and_flags = geom_data.geometry_id;

   if (VK_TEST_BUILD_FLAG_HAS_QUADS) {
      nir_global struct vk_ir_triangle_node_quad *quad = vk_ir_triangle_node_get_quad_ref(node);
      quad->triangle_id = VK_QUAD_TRIANGLE_ID_UNUSED;
   }

   return is_valid;
}

bool
build_aabb(struct vk_aabb *bounds, nir_global float *src_ptr, nir_global struct vk_ir_aabb_node *node, uint32_t geometry_id, uint32_t global_id)
{
   bool is_valid = true;

   for (uint32_t vec = 0; vec < 2; vec++)
   for (uint32_t comp = 0; comp < 3; comp++) {
      float coord = src_ptr[comp + vec * 3];

      if (vec == 0)
         bounds->min[comp] = coord;
      else
         bounds->max[comp] = coord;
   }

   /* An inactive AABB is one for which the minimum X coordinate is NaN. If any other component is
    * NaN, and the first is not, the behavior is undefined. We treat those undefined cases as inactive
    * to filter out NaNs.
    */
   if (bounds->min != bounds->min || bounds->max != bounds->max) {
      if (!VK_TEST_BUILD_FLAG_ALWAYS_ACTIVE)
         return false;

      is_valid = false;
      bounds->min = (float3)(0.0f);
      bounds->max = (float3)(0.0f);
   }

   node->base.aabb = *bounds;
   node->primitive_id = global_id;
   node->geometry_id_and_flags = geometry_id;

   return is_valid;
}

struct vk_aabb
calculate_instance_node_bounds(struct vk_aabb blas_aabb, mat3x4 otw_matrix)
{
   struct vk_aabb aabb;

   /* https://zeux.io/2010/10/17/aabb-from-obb-with-component-wise-abs */
   vec3 blas_aabb_center = (blas_aabb.min + blas_aabb.max) * 0.5f;
   vec3 blas_aabb_extent = (blas_aabb.max - blas_aabb.min) * 0.5f;

   float4 center4 = { blas_aabb_center.x, blas_aabb_center.y, blas_aabb_center.z, 1.0f };

   vec3 new_center = mult_mat4_vec4(mat3x4_to_mat4(otw_matrix), center4).xyz;
   vec3 new_extent = mult_mat3_vec3(mat3_abs(mat3x4_to_mat3(otw_matrix)), blas_aabb_extent);

   aabb.min = new_center - new_extent;
   aabb.max = new_center + new_extent;

   return aabb;
}

bool
build_instance(struct vk_aabb *bounds, nir_global VkAccelerationStructureInstanceKHR *src_ptr, nir_global struct vk_ir_instance_node *node, uint32_t global_id)
{
   VkAccelerationStructureInstanceKHR instance = *src_ptr;

   /* An inactive instance is one whose acceleration structure handle is VK_NULL_HANDLE. Since the active terminology is
    * only relevant for BVH updates, which we do not implement, we can also skip instances with mask == 0.
    */
   if (instance.accelerationStructureReference == 0 || instance.mask == 0)
      return false;

   node->base_ptr = instance.accelerationStructureReference;

   mat4 transform = mat3x4_to_mat4(mat3x4_from_array(instance.transform.matrix));
   node->otw_matrix = mat4_to_mat3x4(transform);

   vk_aabb blas_aabb = *(nir_global struct vk_aabb *)(instance.accelerationStructureReference + spec_constants.bvh_bounds_offset);

   *bounds = calculate_instance_node_bounds(blas_aabb, mat4_to_mat3x4(transform));

#ifdef CALCULATE_FINE_INSTANCE_NODE_BOUNDS
   vec3 blas_aabb_extent = blas_aabb.max - blas_aabb.min;
   float blas_aabb_volume = blas_aabb_extent.x * blas_aabb_extent.y * blas_aabb_extent.z;
   blas_aabb_volume *= op_fabs(mat3_det(mat4_to_mat3(transform)));

   vec3 bounds_extent = bounds->max - bounds->min;
   float bounds_volume = bounds_extent.x * bounds_extent.y * bounds_extent.z;

   /* Only try calculating finer-grained instance node bounds if the volume of the transformed
    * instance AABB is significantly higher than the volume of the BLAS without transformations
    * applied. Otherwise, the finer-grained bounds won't be much smaller and the additional overhead
    * wouldn't be worth it.
    */
   if (bounds_volume > 1.4f * blas_aabb_volume)
      *bounds = CALCULATE_FINE_INSTANCE_NODE_BOUNDS(instance.accelerationStructureReference, mat4_to_mat3x4(transform));
#endif

   if (bounds->min != bounds->min || bounds->max != bounds->max)
      return false;

   node->base.aabb = *bounds;
   node->custom_instance_and_mask = instance.instanceCustomIndex | (instance.mask << 24);
   node->sbt_offset_and_flags = instance.instanceShaderBindingTableRecordOffset | (instance.flags << 24);
   node->instance_id = global_id;

   if (!VK_TEST_BUILD_FLAG_PROPAGATE_CULL_FLAGS)
      return true;

   uint32_t root_flags = 0;
   if (instance.flags & VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR)
      root_flags = VK_BVH_BOX_FLAG_ONLY_OPAQUE;
   else if (instance.flags & VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR)
      root_flags = VK_BVH_BOX_FLAG_NO_OPAQUE;
   else
      root_flags = *(nir_global uint32_t *)(instance.accelerationStructureReference + spec_constants.root_flags_offset);
   node->root_flags = root_flags | ((~instance.mask) << VK_BVH_BOX_FLAGS_INV_CULL_MASK_SHIFT);

   return true;
}

__attribute__((__compute_entry)) void
main()
{
   unsigned3 global_invocation_id = load_global_invocation_id();
   uint32_t global_id = global_invocation_id.x;
   uint32_t primitive_id = args.geom_data.first_id + global_id;

   uint32_t src_offset = global_id * args.geom_data.stride;

   uint32_t dst_stride = vk_ir_node_size(args.geom_data.geometry_type);
   uint32_t node_type;
   if (args.geom_data.geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR)
      node_type = vk_ir_node_triangle;
   else if (args.geom_data.geometry_type == VK_GEOMETRY_TYPE_AABBS_KHR)
      node_type = vk_ir_node_aabb;
   else
      node_type = vk_ir_node_instance;

   uint32_t dst_offset = primitive_id * dst_stride;
   nir_global void *dst_ptr = (nir_global void *)(args.bvh + dst_offset);

   vk_aabb bounds;
   bool is_active;
   if (args.geom_data.geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR) {
      is_active = build_triangle(&bounds, (struct vk_ir_triangle_node *)dst_ptr, args.geom_data, global_id);
   } else if (args.geom_data.geometry_type == VK_GEOMETRY_TYPE_AABBS_KHR) {
      nir_global float *src_ptr = (float *)(args.geom_data.data + src_offset);
      is_active = build_aabb(&bounds, src_ptr, (struct vk_ir_aabb_node *)dst_ptr, args.geom_data.geometry_id, global_id);
   } else {
      nir_global VkAccelerationStructureInstanceKHR *src_ptr = (VkAccelerationStructureInstanceKHR *)(args.geom_data.data + src_offset);
      /* arrayOfPointers */
      if (args.geom_data.stride == 8)
         src_ptr = *(nir_global VkAccelerationStructureInstanceKHR **)src_ptr;

      is_active = build_instance(&bounds, src_ptr, (struct vk_ir_instance_node *)dst_ptr, global_id);
   }

   if (VK_TEST_BUILD_FLAG_ALWAYS_ACTIVE)
      is_active = true;

   uint32_t id = is_active ? pack_ir_node_id(dst_offset, node_type) : VK_BVH_INVALID_NODE;
   nir_global uint32_t *ids = (nir_global uint32_t *)args.ids;
   ids[primitive_id] = id;

   unsigned4 ballot = ballot(is_active);
   uint32_t bit_count = ballot_bit_count_reduce(ballot);
   if (elect())
      deref_atomic(&args.header->active_leaf_count, bit_count, ACCESS_COHERENT, nir_atomic_op_iadd);

   if (is_active) {
      deref_atomic(&args.header->min_bounds[0], to_emulated_float(bounds.min.x), ACCESS_COHERENT, nir_atomic_op_imin);
      deref_atomic(&args.header->min_bounds[1], to_emulated_float(bounds.min.y), ACCESS_COHERENT, nir_atomic_op_imin);
      deref_atomic(&args.header->min_bounds[2], to_emulated_float(bounds.min.z), ACCESS_COHERENT, nir_atomic_op_imin);
      deref_atomic(&args.header->max_bounds[0], to_emulated_float(bounds.max.x), ACCESS_COHERENT, nir_atomic_op_imax);
      deref_atomic(&args.header->max_bounds[1], to_emulated_float(bounds.max.y), ACCESS_COHERENT, nir_atomic_op_imax);
      deref_atomic(&args.header->max_bounds[2], to_emulated_float(bounds.max.z), ACCESS_COHERENT, nir_atomic_op_imax);
   }
}
