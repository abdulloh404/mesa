/*
 * Copyright 2025 Schrödinger, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "mtl_acceleration_structure.h"

struct mtl_acceleration_structure_triangle_geometry_descriptor *
mtl_new_acceleration_structure_triangle_geometry_descriptor(
   uint32_t triangle_count, enum mtl_index_type index_type,
   mtl_buffer *index_buffer, uint64_t index_buffer_offset,
   enum mtl_attribute_format vertex_format, mtl_buffer *vertex_buffer,
   uint64_t vertex_buffer_offset, uint64_t vertex_stride, bool is_opaque,
   mtl_buffer *transform_buffer, uint64_t transform_buffer_offset)
{
   return NULL;
}

struct mtl_acceleration_structure_bounding_box_geometry_descriptor *
mtl_new_acceleration_structure_bounding_box_geometry_descriptor(
   uint32_t bounding_box_count, mtl_buffer *bounding_box_buffer,
   uint64_t bounding_box_buffer_offset, uint64_t bounding_box_stride,
   bool is_opaque)
{
   return NULL;
}

struct mtl_primitive_acceleration_structure_descriptor *
mtl_new_primitive_acceleration_structure_descriptor(
   mtl_acceleration_structure_geometry_descriptor **geometries,
   uint32_t geometry_count, bool allow_refit)
{
   return NULL;
}

struct mtl_instance_acceleration_structure_descriptor *
mtl_new_instance_acceleration_structure_descriptor(
   uint32_t instance_count, mtl_buffer *instance_descriptor_buffer,
   bool allow_refit)
{
   return NULL;
}

struct mtl_acceleration_structure_sizes
mtl_calculate_acceleration_structure_sizes(
   mtl_device *device, mtl_acceleration_structure_descriptor *descriptor)
{
   struct mtl_acceleration_structure_sizes sizes = {0};
   return sizes;
}

size_t
mtl_sizeof_mtl_acceleration_structure_instance_descriptor(void)
{
   return 0u;
}

uint64_t
mtl_acceleration_structure_get_gpu_resource_id(
   mtl_acceleration_structure *accel_struct)
{
   return 0u;
}
