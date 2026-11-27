/*
 * Copyright © 2022 Natalie Vock
 * Copyright © 2025 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

/* Helpers for encoding BVH nodes on different HW generations. */

#ifndef RADV_BVH_ENCODE_H
#define RADV_BVH_ENCODE_H

#include "bvh_defines.h"
#include "c_bvh_helpers.h"
#include "invocation_cluster_c.h"

void
radv_encode_aabb_gfx10_3(struct radv_bvh_aabb_node *dst, const struct vk_ir_aabb_node *src)
{
   dst->primitive_id = src->primitive_id;
   dst->geometry_id_and_flags = src->geometry_id_and_flags;
}

#if ((VK_USED_BUILD_FLAGS & VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS) != 0)
void
radv_encode_instance_gfx10_3(nir_global struct radv_bvh_instance_node *dst, const struct vk_ir_instance_node *src)
{
   nir_global struct radv_accel_struct_header *blas_header = (struct radv_accel_struct_header *)(src->base_ptr);

   uint64_t ptr = addr_to_node(src->base_ptr + blas_header->bvh_offset);
   if (VK_TEST_BUILD_FLAG_PROPAGATE_CULL_FLAGS)
      ptr |= radv_encode_blas_pointer_flags(src->sbt_offset_and_flags >> 24, blas_header->geometry_type);

   dst->bvh_ptr = ptr;
   dst->bvh_offset = blas_header->bvh_offset;

   mat4 transform = mat3x4_to_mat4(src->otw_matrix);
   mat4 inv_transform = transpose_mat4(invert_mat4(transpose_mat4(transform)));
   dst->wto_matrix = mat4_to_mat3x4(inv_transform);
   dst->otw_matrix = mat4_to_mat3x4(transform);

   dst->custom_instance_and_mask = src->custom_instance_and_mask;
   dst->sbt_offset_and_flags = radv_encode_sbt_offset_and_flags(src->sbt_offset_and_flags);
   dst->instance_id = src->instance_id;
}

void
radv_encode_triangle_gfx10_3(struct radv_bvh_triangle_node *dst, const struct vk_ir_triangle_node *src)
{
   uint32_t barycentrics_control = 9;
   if (VK_TEST_BUILD_FLAG_PROPAGATE_CULL_FLAGS) {
      bool opaque = (src->geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0;
      barycentrics_control |= (opaque ? 128 : 0);
   }

   struct radv_bvh_triangle_node dst_node = {
      .coords = src->coords,
      .triangle_id = src->triangle_id,
      .geometry_id_and_flags = src->geometry_id_and_flags,
      .id = barycentrics_control,
   };

   *dst = dst_node;
}
#endif

struct radv_gfx12_box_node_encoder {
   vk_aabb total_bounds;
   vec3 aligned_extent;
};

void
radv_gfx12_box_node_encoder_init(struct radv_gfx12_box_node_encoder *encoder, vk_aabb total_bounds)
{
   encoder->total_bounds = total_bounds;

   vec3 extent = total_bounds.max - total_bounds.min;
   unsigned3 uint_extent = (__bitcast_uint(extent) + 0x7fffff) & 0x7f800000;
   encoder->aligned_extent = __bitcast_float(uint_extent);
}

uint32_t
radv_gfx12_box_node_encoder_get_exponents_count(struct radv_gfx12_box_node_encoder *encoder,
                                                uint32_t child_node_count_minus_one)
{
   unsigned3 extent_exponents = __bitcast_uint(encoder->aligned_extent) >> 23;
   uint32_t result = child_node_count_minus_one << 28;
   result |= extent_exponents.x << 0;
   result |= extent_exponents.y << 8;
   result |= extent_exponents.z << 16;
   return result;
}

uint32_t
to_12bit_quantized_down(float normalized_val)
{
   return (uint32_t)op_umin((uint32_t)(float)op_ffloor(normalized_val * (float)0x1000), 0xfffu);
}

uint32_t
to_12bit_quantized_up(float normalized_val)
{
   return (uint32_t)op_umin((uint32_t)(float)op_fceil(normalized_val * (float)0x1000) - 1, 0xfffu);
}

void
radv_gfx12_box_node_encoder_set_child_bounds(struct radv_gfx12_box_node_encoder *encoder,
                                             struct radv_gfx12_box_child *child, vk_aabb aabb)
{
   vec3 origin = encoder->total_bounds.min;
   vec3 aligned_extent = encoder->aligned_extent;

   vec3 normalized_min = (aabb.min - origin) / aligned_extent;
   vec3 normalized_max = (aabb.max - origin) / aligned_extent;

   child->min_x = to_12bit_quantized_down(normalized_min.x);
   child->min_y = to_12bit_quantized_down(normalized_min.y);
   child->min_z = to_12bit_quantized_down(normalized_min.z);
   child->max_x = to_12bit_quantized_up(normalized_max.x);
   child->max_y = to_12bit_quantized_up(normalized_max.y);
   child->max_z = to_12bit_quantized_up(normalized_max.z);
}

radv_gfx12_box_child
radv_gfx12_box_node_encoder_get_child(struct radv_gfx12_box_node_encoder *encoder, vk_aabb child_aabb, uint32_t type,
                                      uint32_t size, uint32_t flags, uint32_t mask)
{
   struct radv_gfx12_box_child box_child;
   box_child.cull_flags = flags;
   box_child.instance_mask = mask;
   box_child.node_type = type;
   box_child.node_size = size;

   radv_gfx12_box_node_encoder_set_child_bounds(encoder, &box_child, child_aabb);

   return box_child;
}

struct bit_writer {
   uint64_t addr;
   uint32_t offset;
   uint32_t temp;
   uint32_t count;
   uint32_t total_count;
};

void
bit_writer_init(struct bit_writer *writer, uint64_t addr)
{
   writer->addr = addr;
   writer->offset = 0;
   writer->temp = 0;
   writer->count = 0;
   writer->total_count = 0;
}

void
bit_writer_write(struct bit_writer *writer, uint32_t data, uint32_t bit_size)
{
   writer->total_count += bit_size;

   if (writer->count + bit_size >= 32) {
      writer->temp = writer->temp | (data << writer->count);

      nir_global uint32_t *dst = (uint32_t *)(writer->addr + writer->offset);
      *dst = writer->temp;
      writer->offset += 4;

      bit_size = bit_size - (32u - writer->count);
      if (writer->count == 0)
         data = 0;
      else
         data = data >> (32u - writer->count);

      writer->temp = 0;
      writer->count = 0;
   }

   writer->temp = writer->temp | (data << writer->count);
   writer->count += bit_size;
}

void
bit_writer_skip_to(struct bit_writer *writer, uint32_t target)
{
   if (target <= writer->total_count + 32) {
      bit_writer_write(writer, 0, target - writer->total_count);
      return;
   }

   /* Flush the remaining data. */
   if (writer->count > 0) {
      nir_global uint32_t *dst = (uint32_t *)(writer->addr + writer->offset);
      *dst = writer->temp;
      writer->temp = 0;
   }

   writer->count = target % 32;
   writer->total_count = target;
   writer->offset = (target / 32) * 4;
}

void
bit_writer_finish(struct bit_writer *writer)
{
   /* Flush the remaining data. */
   if (writer->count > 0) {
      nir_global uint32_t *dst = (uint32_t *)(writer->addr + writer->offset);
      *dst = writer->temp;
   }

   writer->temp = 0;
   writer->count = 0;
   writer->total_count = 0;
}

#define RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET                                                    \
   (align(RADV_GFX12_PRIMITIVE_NODE_HEADER_SIZE, 32) / 8 + 9 * 2 * 4 + 2 * 4)

void
radv_encode_triangle_single_gfx12(VOID_REF dst, vk_ir_triangle_node src)
{
   struct bit_writer child_writer;
   bit_writer_init(&child_writer, (uint64_t)dst);

   bit_writer_write(&child_writer, 31, 5); /* x_vertex_bits_minus_one */
   bit_writer_write(&child_writer, 31, 5); /* y_vertex_bits_minus_one */
   bit_writer_write(&child_writer, 31, 5); /* z_vertex_bits_minus_one */
   bit_writer_write(&child_writer, 0, 5);  /* trailing_zero_bits */
   bit_writer_write(&child_writer, 14, 4); /* geometry_index_base_bits_div_2 */
   bit_writer_write(&child_writer, 14, 4); /* geometry_index_bits_div_2 */
   bit_writer_write(&child_writer, 0, 3);  /* triangle_pair_count_minus_one */
   bit_writer_write(&child_writer, 0, 1);  /* vertex_type */
   bit_writer_write(&child_writer, 28, 5); /* primitive_index_base_bits */
   bit_writer_write(&child_writer, 28, 5); /* primitive_index_bits */
   bit_writer_write(&child_writer, RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET * 8, 10);

   bit_writer_write(&child_writer, __bitcast_uint(src.coords[0][0]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.coords[0][1]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.coords[0][2]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.coords[1][0]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.coords[1][1]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.coords[1][2]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.coords[2][0]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.coords[2][1]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.coords[2][2]), 32);

   bit_writer_skip_to(&child_writer, RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET * 8 - 28);

   bit_writer_write(&child_writer, src.geometry_id_and_flags & 0xfffffff, 28);
   bit_writer_write(&child_writer, src.triangle_id, 28);

   bit_writer_skip_to(&child_writer, 32 * 32 - RADV_GFX12_PRIMITIVE_NODE_PAIR_DESC_SIZE);

   uint32_t opaque = (src.geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0 ? 1 : 0;

   bit_writer_write(&child_writer, 1, 1);      /* prim_range_stop */
   bit_writer_write(&child_writer, 0, 1);      /* tri1_double_sided */
   bit_writer_write(&child_writer, 0, 1);      /* tri1_opaque */
   bit_writer_write(&child_writer, 0, 4);      /* tri1_v0_index */
   bit_writer_write(&child_writer, 0, 4);      /* tri1_v1_index */
   bit_writer_write(&child_writer, 0, 4);      /* tri1_v2_index */
   bit_writer_write(&child_writer, 0, 1);      /* tri0_double_sided */
   bit_writer_write(&child_writer, opaque, 1); /* tri0_opaque */
   bit_writer_write(&child_writer, 0, 4);      /* tri0_v0_index */
   bit_writer_write(&child_writer, 1, 4);      /* tri0_v1_index */
   bit_writer_write(&child_writer, 2, 4);      /* tri0_v2_index */

   bit_writer_finish(&child_writer);
}

void
radv_encode_triangle_pair_gfx12(VOID_REF dst, vk_ir_triangle_node src0, vk_ir_triangle_node src1)
{
   struct bit_writer child_writer;
   bit_writer_init(&child_writer, (uint64_t)dst);

   bit_writer_write(&child_writer, 31, 5); /* x_vertex_bits_minus_one */
   bit_writer_write(&child_writer, 31, 5); /* y_vertex_bits_minus_one */
   bit_writer_write(&child_writer, 31, 5); /* z_vertex_bits_minus_one */
   bit_writer_write(&child_writer, 0, 5);  /* trailing_zero_bits */
   bit_writer_write(&child_writer, 14, 4); /* geometry_index_base_bits_div_2 */
   bit_writer_write(&child_writer, 14, 4); /* geometry_index_bits_div_2 */
   bit_writer_write(&child_writer, 0, 3);  /* triangle_pair_count_minus_one */
   bit_writer_write(&child_writer, 0, 1);  /* vertex_type */
   bit_writer_write(&child_writer, 28, 5); /* primitive_index_base_bits */
   bit_writer_write(&child_writer, 28, 5); /* primitive_index_bits */
   /* header + (9 floats + geometry_id) * 2 triangles */
   bit_writer_write(&child_writer, RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET * 8, 10);

   bit_writer_write(&child_writer, __bitcast_uint(src0.coords[0][0]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src0.coords[0][1]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src0.coords[0][2]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src0.coords[1][0]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src0.coords[1][1]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src0.coords[1][2]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src0.coords[2][0]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src0.coords[2][1]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src0.coords[2][2]), 32);

   bit_writer_write(&child_writer, __bitcast_uint(src1.coords[0][0]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src1.coords[0][1]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src1.coords[0][2]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src1.coords[1][0]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src1.coords[1][1]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src1.coords[1][2]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src1.coords[2][0]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src1.coords[2][1]), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src1.coords[2][2]), 32);

   bit_writer_skip_to(&child_writer, RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET * 8 - 2 * 28);

   bit_writer_write(&child_writer, src1.geometry_id_and_flags & 0xfffffff, 28);
   bit_writer_write(&child_writer, src0.geometry_id_and_flags & 0xfffffff, 28);
   bit_writer_write(&child_writer, src0.triangle_id, 28);
   bit_writer_write(&child_writer, src1.triangle_id, 28);

   bit_writer_skip_to(&child_writer, 32 * 32 - RADV_GFX12_PRIMITIVE_NODE_PAIR_DESC_SIZE);

   uint32_t opaque0 = (src0.geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0 ? 1 : 0;
   uint32_t opaque1 = (src1.geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0 ? 1 : 0;

   bit_writer_write(&child_writer, 1, 1);       /* prim_range_stop */
   bit_writer_write(&child_writer, 0, 1);       /* tri1_double_sided */
   bit_writer_write(&child_writer, opaque1, 1); /* tri1_opaque */
   bit_writer_write(&child_writer, 3, 4);       /* tri1_v0_index */
   bit_writer_write(&child_writer, 4, 4);       /* tri1_v1_index */
   bit_writer_write(&child_writer, 5, 4);       /* tri1_v2_index */
   bit_writer_write(&child_writer, 0, 1);       /* tri0_double_sided */
   bit_writer_write(&child_writer, opaque0, 1); /* tri0_opaque */
   bit_writer_write(&child_writer, 0, 4);       /* tri0_v0_index */
   bit_writer_write(&child_writer, 1, 4);       /* tri0_v1_index */
   bit_writer_write(&child_writer, 2, 4);       /* tri0_v2_index */

   bit_writer_finish(&child_writer);
}

void
radv_encode_aabb_gfx12(VOID_REF dst, vk_ir_aabb_node src)
{
   struct bit_writer child_writer;
   bit_writer_init(&child_writer, (uint64_t)dst);

   bit_writer_write(&child_writer, 0, 5);  /* x_vertex_bits_minus_one */
   bit_writer_write(&child_writer, 0, 5);  /* y_vertex_bits_minus_one */
   bit_writer_write(&child_writer, 0, 5);  /* z_vertex_bits_minus_one */
   bit_writer_write(&child_writer, 0, 5);  /* trailing_zero_bits */
   bit_writer_write(&child_writer, 14, 4); /* geometry_index_base_bits_div_2 */
   bit_writer_write(&child_writer, 14, 4); /* geometry_index_bits_div_2 */
   bit_writer_write(&child_writer, 0, 3);  /* triangle_pair_count_minus_one */
   bit_writer_write(&child_writer, 0, 1);  /* vertex_type */
   bit_writer_write(&child_writer, 28, 5); /* primitive_index_base_bits */
   bit_writer_write(&child_writer, 28, 5); /* primitive_index_bits */
   bit_writer_write(&child_writer, RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET * 8, 10);

   bit_writer_write(&child_writer, __bitcast_uint(src.base.aabb.min.x), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.base.aabb.min.y), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.base.aabb.min.z), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.base.aabb.max.x), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.base.aabb.max.y), 32);
   bit_writer_write(&child_writer, __bitcast_uint(src.base.aabb.max.z), 32);

   bit_writer_skip_to(&child_writer, RADV_GFX12_UPDATABLE_PRIMITIVE_NODE_INDICES_MIDPOINT_OFFSET * 8 - 28);

   bit_writer_write(&child_writer, src.geometry_id_and_flags & 0xfffffff, 28);
   bit_writer_write(&child_writer, src.primitive_id, 28);

   bit_writer_skip_to(&child_writer, 32 * 32 - RADV_GFX12_PRIMITIVE_NODE_PAIR_DESC_SIZE);

   uint32_t opaque = (src.geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0 ? 1 : 0;

   bit_writer_write(&child_writer, 1, 1);      /* prim_range_stop */
   bit_writer_write(&child_writer, 0, 1);      /* tri1_double_sided */
   bit_writer_write(&child_writer, 0, 1);      /* tri1_opaque */
   bit_writer_write(&child_writer, 0, 4);      /* tri1_v0_index */
   bit_writer_write(&child_writer, 0, 4);      /* tri1_v1_index */
   bit_writer_write(&child_writer, 0, 4);      /* tri1_v2_index */
   bit_writer_write(&child_writer, 0, 1);      /* tri0_double_sided */
   bit_writer_write(&child_writer, opaque, 1); /* tri0_opaque */
   bit_writer_write(&child_writer, 0xf, 4);    /* tri0_v0_index */
   bit_writer_write(&child_writer, 0xf, 4);    /* tri0_v1_index */
   bit_writer_write(&child_writer, 0, 4);      /* tri0_v2_index */

   bit_writer_finish(&child_writer);
}

void
radv_write_instance_filter_gfx12(struct radv_accel_struct_header_gfx12 *dst, struct radv_invocation_cluster *cluster,
                                 vk_aabb total_bounds, vk_aabb bounds, uint32_t valid_child_count_minus_one)
{
   struct radv_gfx12_box_node_encoder encoder;
   radv_gfx12_box_node_encoder_init(&encoder, total_bounds);

   struct radv_gfx12_box_child child = {
      .min_x = 0xfff,
      .min_y = 0xfff,
      .min_z = 0xfff,
   };

   if (cluster->invocation_index == 0) {
      dst->instance_child_count_exponents = radv_gfx12_box_node_encoder_get_exponents_count(&encoder, 0);
      child = radv_gfx12_box_node_encoder_get_child(&encoder, total_bounds, 5, 0, 0, 0xff);
   }

   if (cluster->invocation_index < 4) {
      dst->instance_children[cluster->invocation_index] = child;
   }
}

/* Writes both the HW node and user data. */
void
radv_encode_instance_gfx12(struct radv_gfx12_instance_node *dst, vk_ir_instance_node src, uint32_t parent_id)
{
   struct radv_accel_struct_header_gfx12 blas_header =
      *(nir_global struct radv_accel_struct_header_gfx12 *)(src.base_ptr);

   mat4 transform = mat3x4_to_mat4(src.otw_matrix);
   mat4 wto_matrix = transpose_mat4(invert_mat4(transpose_mat4(transform)));

   dst->wto_matrix = mat4_to_mat3x4(wto_matrix);

   uint32_t flags = src.sbt_offset_and_flags >> 24;
   uint32_t instance_pointer_flags = 0;

   uint64_t bvh_addr = addr_to_node(src.base_ptr + blas_header.base.bvh_offset);
   bvh_addr |= radv_encode_blas_pointer_flags(flags, blas_header.base.geometry_type);
   dst->pointer_flags_bvh_addr = bvh_addr;

   dst->parent_id = parent_id;
   dst->cull_mask_user_data = (src.sbt_offset_and_flags & 0xffffff) | (src.custom_instance_and_mask & 0xff000000);

   dst->origin = blas_header.base.aabb.min;
   dst->child_count_exponents = blas_header.instance_child_count_exponents;
   dst->children = blas_header.instance_children;

   nir_global struct radv_gfx12_instance_node_user_data *user_data =
      (struct radv_gfx12_instance_node_user_data *)(dst + 1);
   user_data->otw_matrix = src.otw_matrix;
   user_data->custom_instance = src.custom_instance_and_mask & 0xffffff;
   user_data->instance_index = src.instance_id;
   user_data->bvh_offset = blas_header.base.bvh_offset;
   user_data->leaf_node_offsets_offset = blas_header.base.leaf_node_offsets_offset;
}

#endif
