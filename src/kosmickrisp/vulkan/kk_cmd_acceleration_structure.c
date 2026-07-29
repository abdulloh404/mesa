/*
 * Copyright 2025 Schrödinger, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "kosmickrisp/bridge/vk_to_mtl_map.h"

#include "kk_acceleration_structure.h"
#include "kk_bo.h"
#include "kk_buffer.h"
#include "kk_cmd_buffer.h"
#include "kk_entrypoints.h"
#include "kk_instance.h"
#include "kk_query_pool.h"

#include "kosmickrisp/bridge/mtl_bridge.h"
#include "kosmickrisp/bridge/mtl_encoder.h"

#include "util/u_dynarray.h"
#include "vk_physical_device.h"

static_assert(offsetof(struct acceleration_structure_header,
                       sbt_offsets_buffer_address) == 64,
              "MSL acceleration-structure header layout mismatch");
static_assert(offsetof(struct acceleration_structure_header,
                       geometry_flags_buffer_address) == 80,
              "MSL acceleration-structure header layout mismatch");
static_assert(offsetof(struct acceleration_structure_header,
                       instance_geom_flags_buffers_address) == 88,
              "MSL acceleration-structure header layout mismatch");
static_assert(offsetof(struct acceleration_structure_header,
                       instance_flags_address) == 96,
              "MSL acceleration-structure header layout mismatch");

/* Upper bound on how many times a TLAS build re-sizes the BLAS lookup
 * snapshot when the device-global registry mutates underneath it. */
#define KK_BLAS_SNAPSHOT_MAX_ATTEMPTS 8u

struct mtl_buffer_range {
   mtl_buffer *buffer;
   /* Offset of the resolved device address inside buffer. */
   size_t offset;
   /* Bytes still owned by the VkBuffer from offset onwards. */
   size_t size;
};

static struct kk_bo *
kk_cmd_allocate_buffer(struct kk_cmd_buffer *cmd, size_t size, size_t alignment)
{
   struct kk_device *dev = kk_cmd_buffer_device(cmd);
   struct kk_bo *bo = NULL;
   VkResult result = kk_alloc_bo(dev, &cmd->vk.base, size, alignment, &bo);
   if (result != VK_SUCCESS) {
      vk_command_buffer_set_error(&cmd->vk, result);
      return NULL;
   }

   util_dynarray_append(&cmd->large_bos, bo);
   return bo;
}

static mtl_compute_encoder *
kk_compute_encoder(struct kk_cmd_buffer *cmd)
{
   return cs_get_compute(cmd, true);
}

static mtl_blit_encoder *
kk_blit_encoder(struct kk_cmd_buffer *cmd)
{
   return (mtl_blit_encoder *)cs_get_compute(cmd, true);
}

static mtl_acceleration_structure_encoder *
kk_acceleration_structure_encoder(struct kk_cmd_buffer *cmd)
{
   return (mtl_acceleration_structure_encoder *)cs_get_compute(cmd, true);
}

static void
kk_compute_set_buffer(struct kk_cmd_buffer *cmd, mtl_buffer *buffer,
                      size_t offset, uint32_t index)
{
   uint64_t address = buffer ? mtl_buffer_get_gpu_address(buffer) + offset : 0;
   mtl_set_address(cmd->argument_table, address, index);
}

/* The helper kernels below take their operands through the low argument-table
 * indices, which overlap the slots the rest of the driver keeps bound for the
 * lifetime of the command buffer: the descriptor root at 0 and the device
 * sampler table at 1.  Only the ray tracing flush rebinds the sampler table,
 * so every helper dispatch has to put both slots back once it is encoded. */
static void
kk_compute_restore_reserved_bindings(struct kk_cmd_buffer *cmd)
{
   struct kk_device *dev = kk_cmd_buffer_device(cmd);
   mtl_set_address(cmd->argument_table, cmd->state.root_addr, 0u);
   mtl_set_address(cmd->argument_table, dev->samplers.table.bo->gpu, 1u);
}

static void
kk_cmd_write_u32(struct kk_cmd_buffer *cmd, uint64_t address, uint32_t value)
{
   kk_cmd_write(cmd, (struct libkk_imm_write){address, value});
}

static void
kk_cmd_write_u64(struct kk_cmd_buffer *cmd, uint64_t address, uint64_t value)
{
   kk_cmd_write_u32(cmd, address, value);
   kk_cmd_write_u32(cmd, address + sizeof(uint32_t), value >> 32);
}

/* Points the destination header away from every side table and clears the
 * counts that gate their use. Callers use this when a partially recorded
 * update has to be abandoned: the buffers the header used to name are already
 * queued for release, so leaving a non-zero count next to a stale address
 * would make a later trace dereference freed memory. */
static void
kk_cmd_clear_acceleration_structure_metadata(
   struct kk_cmd_buffer *cmd, struct kk_acceleration_structure *accel)
{
   accel->geometry_count = 0;
   accel->instance_count = 0;
   accel->geometry_flags_buffer = NULL;
   accel->instance_blas_handles_buffer = NULL;
   accel->instance_sbt_offsets_buffer = NULL;
   accel->instance_geom_flags_buffers = NULL;
   accel->instance_flags = NULL;

   kk_cmd_write_u32(
      cmd,
      accel->header_address +
         offsetof(struct acceleration_structure_header, geometry_count),
      0);
   kk_cmd_write_u64(
      cmd,
      accel->header_address + offsetof(struct acceleration_structure_header,
                                       geometry_flags_buffer_address),
      0);
   kk_cmd_write_u32(
      cmd,
      accel->header_address +
         offsetof(struct acceleration_structure_header, instance_count),
      0);
   kk_cmd_write_u64(
      cmd,
      accel->header_address + offsetof(struct acceleration_structure_header,
                                       sbt_offsets_buffer_address),
      0);
   kk_cmd_write_u64(
      cmd,
      accel->header_address + offsetof(struct acceleration_structure_header,
                                       instance_geom_flags_buffers_address),
      0);
   kk_cmd_write_u64(
      cmd,
      accel->header_address +
         offsetof(struct acceleration_structure_header, instance_flags_address),
      0);
}

static struct mtl_buffer_range
mtl_buffer_from_device_address(struct kk_device *device,
                               VkDeviceAddress address)
{
   struct mtl_buffer_range range = {0};

   // Look up the buffer by address
   simple_mtx_lock(&device->buffer_addr_lock);
   struct kk_buffer *buffer =
      kk_buffer_get_buffer_from_device_address_no_lock(device, address);
   if (buffer) {
      /* The interval is keyed on the VkBuffer's device address, which may sit
       * inside mtl_handle rather than at its base. */
      uint64_t offset_in_vk_buffer =
         address - buffer->interval_node.interval.start;
      range.buffer = buffer->mtl_handle;
      range.offset = buffer->mtl_handle_offset + offset_in_vk_buffer;
      range.size = buffer->vk.size - MIN2(buffer->vk.size, offset_in_vk_buffer);
   }
   simple_mtx_unlock(&device->buffer_addr_lock);

   return range;
}

/* Metal requires 4-byte aligned vertex buffer offset for acceleration
 * structures. When the source offset is not 4-byte aligned, copy to an aligned
 * buffer. */
static struct kk_bo *
kk_copy_vertex_data_aligned(struct kk_cmd_buffer *cmd, mtl_buffer *src_buffer,
                            size_t src_offset, size_t size)
{
   struct kk_bo *aligned_bo = kk_cmd_allocate_buffer(cmd, size, 4u);
   if (!aligned_bo)
      return NULL;

   mtl_blit_encoder *blit = kk_blit_encoder(cmd);
   mtl_copy_from_buffer_to_buffer(blit, src_buffer, src_offset, aligned_bo->map,
                                  0, size);

   return aligned_bo;
}

static struct kk_bo *
kk_expand_aabbs(struct kk_cmd_buffer *cmd, struct kk_device *device,
                mtl_buffer *src_buffer, size_t src_offset, uint32_t aabb_count,
                uint32_t stride)
{
   size_t expanded_buffer_size = (size_t)aabb_count * (size_t)stride;
   struct kk_bo *expanded_bo =
      kk_cmd_allocate_buffer(cmd, expanded_buffer_size, 256u);
   if (!expanded_bo)
      return NULL;

   struct {
      uint32_t aabb_count;
      uint32_t stride;
   } params = {
      .aabb_count = aabb_count,
      .stride = stride,
   };

   struct kk_bo *uniform_bo = kk_cmd_allocate_buffer(cmd, sizeof(params), 256u);
   if (!uniform_bo)
      return NULL;

   memcpy(uniform_bo->cpu, &params, sizeof(params));

   mtl_compute_encoder *encoder = kk_compute_encoder(cmd);
   mtl_compute_pipeline_state *pipeline =
      kk_device_lib_pipeline(device, KK_LIB_EXPAND_AABBS);
   mtl_compute_set_pipeline_state(encoder, pipeline);

   /* Buffer[0] (In): Source AABB buffer */
   kk_compute_set_buffer(cmd, src_buffer, src_offset, 0u);
   /* Buffer[1] (Out): Expanded AABB buffer */
   kk_compute_set_buffer(cmd, expanded_bo->map, 0u, 1u);
   /* Buffer[2] (In): Uniform params */
   kk_compute_set_buffer(cmd, uniform_bo->map, 0u, 2u);

   /* Dispatch compute shader */
   uint32_t threadgroup_size = 64u;
   struct mtl_size grid_size = {
      .x = aabb_count,
      .y = 1,
      .z = 1,
   };
   struct mtl_size local_size = {
      .x = threadgroup_size,
      .y = 1,
      .z = 1,
   };
   mtl_dispatch_threads(encoder, grid_size, local_size);

   /* The acceleration-structure build consumes the expanded buffer below in
    * the same Metal 4 compute encoder.  Make the expansion writes visible
    * before the procedural geometry builder reads them. */
   mtl_barrier_after_encoder_stages(encoder, MTL_STAGE_DISPATCH,
                                    MTL_STAGE_ACCELERATION_STRUCTURE);
   kk_compute_restore_reserved_bindings(cmd);

   return expanded_bo;
}

static struct kk_bo *
kk_flatten_instance_array_of_pointers(struct kk_cmd_buffer *cmd,
                                      struct kk_device *device,
                                      mtl_buffer *src_buffer, size_t src_offset,
                                      uint32_t instance_count)
{
   size_t flat_buffer_size =
      instance_count * sizeof(VkAccelerationStructureInstanceKHR);
   struct kk_bo *flat_bo = kk_cmd_allocate_buffer(cmd, flat_buffer_size, 256u);
   if (!flat_bo)
      return NULL;

   struct {
      uint32_t instance_count;
   } params = {
      .instance_count = instance_count,
   };

   struct kk_bo *uniform_bo = kk_cmd_allocate_buffer(cmd, sizeof(params), 256u);
   if (!uniform_bo)
      return NULL;

   memcpy(uniform_bo->cpu, &params, sizeof(params));

   mtl_compute_encoder *encoder = kk_compute_encoder(cmd);
   mtl_compute_pipeline_state *pipeline =
      kk_device_lib_pipeline(device, KK_LIB_FLATTEN_INSTANCE_ARRAY_OF_POINTERS);
   mtl_compute_set_pipeline_state(encoder, pipeline);

   /* Buffer[0] (In): Array of pointers to VkAccelerationStructureInstanceKHR */
   kk_compute_set_buffer(cmd, src_buffer, src_offset, 0u);
   /* Buffer[1] (Out): Flat array of VkAccelerationStructureInstanceKHR */
   kk_compute_set_buffer(cmd, flat_bo->map, 0u, 1u);
   /* Buffer[2] (In): Uniform params */
   kk_compute_set_buffer(cmd, uniform_bo->map, 0u, 2u);

   /* Dispatch compute shader */
   uint32_t threadgroup_size = 64u;
   struct mtl_size grid_size = {
      .x = instance_count,
      .y = 1,
      .z = 1,
   };
   struct mtl_size local_size = {
      .x = threadgroup_size,
      .y = 1,
      .z = 1,
   };
   mtl_dispatch_threads(encoder, grid_size, local_size);

   mtl_barrier_after_encoder_stages(encoder, MTL_STAGE_DISPATCH,
                                    MTL_STAGE_DISPATCH);
   kk_compute_restore_reserved_bindings(cmd);

   return flat_bo;
}

static mtl_acceleration_structure_triangle_geometry_descriptor *
kk_create_acceleration_structure_descriptor_triangle_geometry(
   struct kk_device *device, struct kk_cmd_buffer *cmd,
   const VkAccelerationStructureGeometryTrianglesDataKHR *tri_data,
   const VkAccelerationStructureBuildRangeInfoKHR *range_info,
   uint32_t triangle_count, bool is_opaque)
{
   enum mtl_attribute_format vertex_format =
      vk_acceleration_structure_vertex_format_to_mtl_attribute_format(
         tri_data->vertexFormat);
   enum mtl_index_type index_type;
   if (tri_data->indexType == VK_INDEX_TYPE_NONE_KHR) {
      // No indices - Metal should use sequential triangle indexing
      index_type = MTL_INDEX_TYPE_UINT32; // Doesn't matter, buffer is NULL
   } else {
      index_type = vk_index_type_to_mtl_index_type(tri_data->indexType);
   }
   struct mtl_buffer_range index_range =
      mtl_buffer_from_device_address(device, tri_data->indexData.deviceAddress);
   mtl_buffer *index_buffer = index_range.buffer;
   uint64_t index_buffer_offset = index_range.offset;
   struct mtl_buffer_range vertex_range = mtl_buffer_from_device_address(
      device, tri_data->vertexData.deviceAddress);
   mtl_buffer *vertex_buffer = vertex_range.buffer;
   uint64_t vertex_buffer_offset = vertex_range.offset;
   uint64_t vertex_bytes_left = vertex_range.size;
   uint64_t vertex_stride = tri_data->vertexStride;

   if (range_info) {
      uint64_t first_vertex_bytes =
         (uint64_t)range_info->firstVertex * vertex_stride;
      vertex_buffer_offset += first_vertex_bytes;
      vertex_bytes_left -= MIN2(vertex_bytes_left, first_vertex_bytes);
      if (tri_data->indexType == VK_INDEX_TYPE_NONE_KHR) {
         vertex_buffer_offset += range_info->primitiveOffset;
         vertex_bytes_left -=
            MIN2(vertex_bytes_left, (uint64_t)range_info->primitiveOffset);
      } else {
         index_buffer_offset += range_info->primitiveOffset;
      }
   }

   /* Metal requires 4-byte aligned vertex buffer offset. Copy to aligned
    * buffer if needed.  The geometry does not have to start at the base of
    * its VkBuffer, so bound the staged range by what the buffer still owns:
    * a blit whose source range runs past the end of the MTLBuffer is
    * rejected by Metal. */
   if (cmd && (vertex_buffer_offset % 4) != 0 && vertex_bytes_left > 0) {
      size_t vertex_data_size =
         MIN2(((size_t)tri_data->maxVertex + 1u) * (size_t)vertex_stride,
              (size_t)vertex_bytes_left);
      struct kk_bo *aligned_bo = kk_copy_vertex_data_aligned(
         cmd, vertex_buffer, vertex_buffer_offset, vertex_data_size);
      if (!aligned_bo)
         return NULL;

      vertex_buffer = aligned_bo->map;
      vertex_buffer_offset = 0;
   }

   // Handle optional transform data
   mtl_buffer *transform_buffer = NULL;
   uint64_t transform_buffer_offset = 0;
   if (tri_data->transformData.deviceAddress != 0) {
      struct mtl_buffer_range transform_range = mtl_buffer_from_device_address(
         device, tri_data->transformData.deviceAddress);
      transform_buffer = transform_range.buffer;
      transform_buffer_offset = transform_range.offset;
      if (range_info)
         transform_buffer_offset += range_info->transformOffset;
   }

   mtl_acceleration_structure_triangle_geometry_descriptor *descriptor =
      mtl_new_acceleration_structure_triangle_geometry_descriptor(
         triangle_count, index_type, index_buffer, index_buffer_offset,
         vertex_format, vertex_buffer, vertex_buffer_offset, vertex_stride,
         is_opaque, transform_buffer, transform_buffer_offset);

   return descriptor;
}

static mtl_acceleration_structure_descriptor *
kk_create_acceleration_structure_descriptor_blas(
   struct kk_device *device,
   const VkAccelerationStructureBuildGeometryInfoKHR *pBuildInfo,
   const uint32_t *pMaxPrimitiveCounts,
   const VkAccelerationStructureBuildRangeInfoKHR *range_infos,
   struct kk_cmd_buffer *cmd)
{
   struct util_dynarray geom_descriptors;
   util_dynarray_init(&geom_descriptors, NULL);

   /* Metal rejects a primitive AS descriptor with no geometry descriptors.
    * Represent a Vulkan BLAS with geometryCount == 0 as one zero-triangle
    * Metal geometry.  The dummy buffer is required only when encoding the
    * build; size queries accept an empty buffer range. */
   if (pBuildInfo->geometryCount == 0) {
      mtl_buffer *dummy_buffer = NULL;
      if (cmd) {
         struct kk_bo *dummy_bo = kk_cmd_allocate_buffer(cmd, 256, 256);
         if (!dummy_bo)
            goto fail;

         dummy_buffer = dummy_bo->map;
      }

      mtl_acceleration_structure_geometry_descriptor *dummy_geometry =
         (mtl_acceleration_structure_geometry_descriptor *)
            mtl_new_acceleration_structure_triangle_geometry_descriptor(
               0, MTL_INDEX_TYPE_UINT32, NULL, 0, MTL_ATTRIBUTE_FORMAT_FLOAT3,
               dummy_buffer, 0, 3 * sizeof(float), true, NULL, 0);
      if (!dummy_geometry)
         goto fail;

      util_dynarray_append_typed(
         &geom_descriptors, mtl_acceleration_structure_geometry_descriptor *,
         dummy_geometry);
   }

   for (uint32_t i = 0; i < pBuildInfo->geometryCount; i++) {
      const VkAccelerationStructureGeometryKHR *geometry;
      if (pBuildInfo->pGeometries != NULL) {
         geometry = &pBuildInfo->pGeometries[i];
      } else {
         geometry = pBuildInfo->ppGeometries[i];
      }

      struct mtl_acceleration_structure_geometry_descriptor *mtl_descriptor =
         NULL;

      switch (geometry->geometryType) {
      case VK_GEOMETRY_TYPE_TRIANGLES_KHR: {
         const VkAccelerationStructureGeometryTrianglesDataKHR *tri_data =
            &geometry->geometry.triangles;

         uint32_t triangle_count = range_infos ? range_infos[i].primitiveCount
                                               : pMaxPrimitiveCounts[i];

         /* This means that the geometry will ignore IFT even if it has the
          * VK_GEOMETRY_OPAQUE_BIT_KHR flag set. For triangle geometries, this
          * always needs to be true.
          */
         bool is_opaque = true;

         mtl_descriptor = (mtl_acceleration_structure_geometry_descriptor *)
            kk_create_acceleration_structure_descriptor_triangle_geometry(
               device, cmd, tri_data, range_infos ? &range_infos[i] : NULL,
               triangle_count, is_opaque);
      } break;
      case VK_GEOMETRY_TYPE_AABBS_KHR: {
         const VkAccelerationStructureGeometryAabbsDataKHR *aabb_data =
            &geometry->geometry.aabbs;
         uint32_t aabb_count = range_infos ? range_infos[i].primitiveCount
                                           : pMaxPrimitiveCounts[i];
         uint32_t stride = (uint32_t)aabb_data->stride;

         mtl_buffer *aabb_buffer = NULL;
         uint64_t aabb_buffer_offset = 0;
         if (aabb_data->data.deviceAddress) {
            struct mtl_buffer_range aabb_range = mtl_buffer_from_device_address(
               device, aabb_data->data.deviceAddress);
            aabb_buffer = aabb_range.buffer;
            aabb_buffer_offset = aabb_range.offset;
            if (range_infos)
               aabb_buffer_offset += range_infos[i].primitiveOffset;

            /* Expand AABBs to work around Metal's exclusive boundary testing.
             * A zero-primitive geometry has nothing to expand and would
             * otherwise request a zero-sized allocation and a zero-sized
             * dispatch. */
            if (cmd && range_infos && aabb_count > 0) {
               struct kk_bo *expanded_bo =
                  kk_expand_aabbs(cmd, device, aabb_buffer, aabb_buffer_offset,
                                  aabb_count, stride);
               if (!expanded_bo)
                  goto fail;

               aabb_buffer = expanded_bo->map;
               aabb_buffer_offset = 0;
            }
         }

         bool is_opaque = geometry->flags & VK_GEOMETRY_OPAQUE_BIT_KHR;

         mtl_descriptor = (mtl_acceleration_structure_geometry_descriptor *)
            mtl_new_acceleration_structure_bounding_box_geometry_descriptor(
               aabb_count, aabb_buffer, aabb_buffer_offset, stride, is_opaque);
      } break;
      default:
         UNREACHABLE("Unsupported geometry type");
         break;
      }
      if (!mtl_descriptor)
         goto fail;

      util_dynarray_append_typed(
         &geom_descriptors, mtl_acceleration_structure_geometry_descriptor *,
         mtl_descriptor);
   }
   struct mtl_primitive_acceleration_structure_descriptor *primitive_desc =
      mtl_new_primitive_acceleration_structure_descriptor(
         (mtl_acceleration_structure_geometry_descriptor **)
            geom_descriptors.data,
         MAX2(pBuildInfo->geometryCount, 1),
         pBuildInfo->flags &
            VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR);
   if (!primitive_desc && cmd)
      vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);

   util_dynarray_foreach(&geom_descriptors,
                         mtl_acceleration_structure_geometry_descriptor *,
                         descriptor)
      mtl_release(*descriptor);

   util_dynarray_fini(&geom_descriptors);
   return (mtl_acceleration_structure_descriptor *)primitive_desc;

fail:
   if (cmd)
      vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);

   util_dynarray_foreach(&geom_descriptors,
                         mtl_acceleration_structure_geometry_descriptor *,
                         descriptor)
      mtl_release(*descriptor);
   util_dynarray_fini(&geom_descriptors);
   return NULL;
}

static mtl_acceleration_structure_descriptor *
kk_create_acceleration_structure_descriptor_tlas(
   struct kk_device *device,
   const VkAccelerationStructureBuildGeometryInfoKHR *pBuildInfo,
   const uint32_t *pMaxPrimitiveCounts,
   const VkAccelerationStructureBuildRangeInfoKHR *range_infos,
   const struct kk_bo *instance_descriptor_buffer_object)
{
   uint32_t instance_count =
      range_infos ? range_infos[0].primitiveCount : pMaxPrimitiveCounts[0];

   assert(pBuildInfo->geometryCount == 1);
   const VkAccelerationStructureGeometryKHR *geometry;
   if (pBuildInfo->pGeometries != NULL) {
      geometry = &pBuildInfo->pGeometries[0];
   } else {
      geometry = pBuildInfo->ppGeometries[0];
   }

   assert(geometry->geometryType == VK_GEOMETRY_TYPE_INSTANCES_KHR);

   /* The descriptor is indirect, so Metal resolves the BLASes through the
    * resource IDs in the instance descriptors. Residency is handled when each
    * acceleration structure is created. */
   mtl_buffer *instance_descriptor_buffer =
      instance_descriptor_buffer_object ? instance_descriptor_buffer_object->map
                                        : NULL;

   struct mtl_instance_acceleration_structure_descriptor *mtl_descriptor =
      mtl_new_instance_acceleration_structure_descriptor(
         instance_count, instance_descriptor_buffer,
         pBuildInfo->flags &
            VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR);
   return (mtl_acceleration_structure_descriptor *)mtl_descriptor;
}

static void
kk_cmd_build_bottom_level_acceleration_structure(
   struct kk_device *device, struct kk_cmd_buffer *cmd,
   const VkAccelerationStructureBuildGeometryInfoKHR *build_info,
   const VkAccelerationStructureBuildRangeInfoKHR *range_infos)
{
   VK_FROM_HANDLE(kk_acceleration_structure, accel_struct,
                  build_info->dstAccelerationStructure);

   mtl_acceleration_structure_descriptor *primitive_desc =
      kk_create_acceleration_structure_descriptor_blas(device, build_info, NULL,
                                                       range_infos, cmd);
   if (!primitive_desc) {
      vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
      return;
   }

   mtl_acceleration_structure_encoder *encoder =
      kk_acceleration_structure_encoder(cmd);

   struct mtl_buffer_range scratch_range = mtl_buffer_from_device_address(
      device, build_info->scratchData.deviceAddress);
   mtl_buffer *scratch_buffer = scratch_range.buffer;
   uint64_t scratch_buffer_offset = scratch_range.offset;

   if (build_info->mode == VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR) {
      VK_FROM_HANDLE(kk_acceleration_structure, src_accel_struct,
                     build_info->srcAccelerationStructure);
      mtl_refit_acceleration_structure(
         encoder, (mtl_acceleration_structure *)src_accel_struct->mtl_handle,
         (mtl_acceleration_structure *)accel_struct->mtl_handle,
         (mtl_acceleration_structure_descriptor *)primitive_desc,
         scratch_buffer, scratch_buffer_offset);
   } else {
      assert(build_info->mode ==
             VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR);
      mtl_build_acceleration_structure(
         encoder, (mtl_acceleration_structure *)accel_struct->mtl_handle,
         (mtl_acceleration_structure_descriptor *)primitive_desc,
         scratch_buffer, scratch_buffer_offset);
   }
   mtl_release(primitive_desc);

   /* Create and populate geometry flags buffer for any-hit shader invocation
    * logic */
   uint32_t geometry_count = build_info->geometryCount;

   if (geometry_count > 0) {
      /* Allocate host-side buffer for geometry flags */
      uint8_t *geometry_flags = malloc(geometry_count * sizeof(uint8_t));
      if (!geometry_flags) {
         kk_cmd_clear_acceleration_structure_metadata(cmd, accel_struct);
         vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_HOST_MEMORY);
         return;
      }

      /* Populate flags from build_info */
      for (uint32_t i = 0; i < geometry_count; i++) {
         const VkAccelerationStructureGeometryKHR *geometry;
         if (build_info->pGeometries != NULL) {
            geometry = &build_info->pGeometries[i];
         } else {
            geometry = build_info->ppGeometries[i];
         }

         geometry_flags[i] = geometry->flags;
      }

      /* Create Metal buffer and copy data */
      accel_struct->geometry_flags_buffer =
         mtl_new_buffer_with_length_on_device(device->mtl_handle,
                                              geometry_count * sizeof(uint8_t),
                                              MTL_RESOURCE_STORAGE_MODE_SHARED);

      if (!accel_struct->geometry_flags_buffer) {
         free(geometry_flags);
         kk_cmd_clear_acceleration_structure_metadata(cmd, accel_struct);
         vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
         return;
      }

      void *buffer_data = mtl_get_contents(accel_struct->geometry_flags_buffer);
      if (!buffer_data) {
         mtl_release(accel_struct->geometry_flags_buffer);
         free(geometry_flags);
         kk_cmd_clear_acceleration_structure_metadata(cmd, accel_struct);
         vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
         return;
      }

      kk_device_add_allocation_to_residency_set(
         device, accel_struct->geometry_flags_buffer);
      kk_acceleration_structure_retire_metadata_buffers(cmd, accel_struct);
      kk_acceleration_structure_track_metadata_buffer(
         accel_struct, accel_struct->geometry_flags_buffer);
      memcpy(buffer_data, geometry_flags, geometry_count * sizeof(uint8_t));
      free(geometry_flags);
      accel_struct->geometry_count = geometry_count;

      /* Update header with geometry count and buffer address */
      VkDeviceAddress geom_flags_buffer_address =
         mtl_buffer_get_gpu_address(accel_struct->geometry_flags_buffer);

      kk_cmd_write_u32(
         cmd,
         accel_struct->header_address +
            offsetof(struct acceleration_structure_header, geometry_count),
         geometry_count);
      kk_cmd_write_u64(cmd,
                       accel_struct->header_address +
                          offsetof(struct acceleration_structure_header,
                                   geometry_flags_buffer_address),
                       geom_flags_buffer_address);
   } else {
      accel_struct->geometry_count = 0;
      accel_struct->geometry_flags_buffer = NULL;
      kk_cmd_write_u32(
         cmd,
         accel_struct->header_address +
            offsetof(struct acceleration_structure_header, geometry_count),
         0);
      kk_cmd_write_u64(cmd,
                       accel_struct->header_address +
                          offsetof(struct acceleration_structure_header,
                                   geometry_flags_buffer_address),
                       0);
   }

   /* Register BLAS in serialization map for TLAS lookups */
   /* Use header_address which is what GetAccelerationStructureDeviceAddressKHR
    * returns */
   VkDeviceAddress blas_address = accel_struct->header_address;
   simple_mtx_lock(&device->as_serialization_lock);
   _mesa_hash_table_u64_insert(device->as_serialization_map, blas_address,
                               accel_struct);
   simple_mtx_unlock(&device->as_serialization_lock);
}

struct kk_instance_metadata_buffers {
   mtl_buffer *sbt_offsets;
   mtl_buffer *geometry_flags_addresses;
   mtl_buffer *instance_flags;
   mtl_buffer *blas_handles;
};

static mtl_buffer *
kk_new_acceleration_structure_metadata_buffer(struct kk_device *device,
                                              size_t size)
{
   mtl_buffer *buffer = mtl_new_buffer_with_length_on_device(
      device->mtl_handle, size, MTL_RESOURCE_STORAGE_MODE_SHARED);
   if (buffer)
      kk_device_add_allocation_to_residency_set(device, buffer);

   return buffer;
}

/* Allocates a metadata buffer owned by dst_as and records a GPU copy of
 * src_buffer into it. Returns NULL if src_buffer is NULL, size is 0 or the
 * allocation fails. */
static mtl_buffer *
kk_clone_acceleration_structure_metadata_buffer(
   struct kk_device *device, mtl_compute_encoder *encoder,
   struct kk_acceleration_structure *dst_as, mtl_buffer *src_buffer,
   size_t src_offset, size_t size)
{
   if (!src_buffer || size == 0)
      return NULL;

   mtl_buffer *dst_buffer =
      kk_new_acceleration_structure_metadata_buffer(device, size);
   if (!dst_buffer)
      return NULL;

   kk_acceleration_structure_track_metadata_buffer(dst_as, dst_buffer);
   mtl_copy_from_buffer_to_buffer(encoder, src_buffer, src_offset, dst_buffer,
                                  0, size);

   return dst_buffer;
}

/* Hands freshly built instance side tables to the command buffer instead of
 * releasing them outright. The descriptor fill dispatch that names them is
 * already encoded, so they have to stay alive until that GPU work retires. */
static void
kk_retire_instance_metadata_buffers(
   struct kk_cmd_buffer *cmd, struct kk_instance_metadata_buffers *metadata)
{
   mtl_buffer **buffers[] = {
      &metadata->sbt_offsets,
      &metadata->geometry_flags_addresses,
      &metadata->instance_flags,
      &metadata->blas_handles,
   };

   for (uint32_t i = 0; i < ARRAY_SIZE(buffers); i++) {
      if (!*buffers[i])
         continue;

      kk_cmd_buffer_retire_buffer(cmd, *buffers[i]);
      *buffers[i] = NULL;
   }
}

static void
kk_release_instance_metadata_buffers(
   struct kk_device *device, struct kk_instance_metadata_buffers *metadata)
{
   mtl_buffer **buffers[] = {
      &metadata->sbt_offsets,
      &metadata->geometry_flags_addresses,
      &metadata->instance_flags,
      &metadata->blas_handles,
   };

   for (uint32_t i = 0; i < ARRAY_SIZE(buffers); i++) {
      if (!*buffers[i])
         continue;

      kk_device_remove_allocation_from_residency_set(device, *buffers[i]);
      mtl_release(*buffers[i]);
      *buffers[i] = NULL;
   }
}

static struct kk_bo *
kk_prepare_instance_descriptors(
   struct kk_device *device, struct kk_cmd_buffer *cmd,
   const VkAccelerationStructureBuildGeometryInfoKHR *build_info,
   const VkAccelerationStructureBuildRangeInfoKHR *range_info,
   uint32_t instance_count, mtl_buffer *tlas_header_buffer,
   struct kk_instance_metadata_buffers *metadata)
{
   /* Buffer[0] (In): VkAccelerationStructureInstanceKHR buffer */
   const VkAccelerationStructureGeometryKHR *geometry =
      build_info->pGeometries ? &build_info->pGeometries[0]
                              : build_info->ppGeometries[0];
   VkAccelerationStructureGeometryInstancesDataKHR instance_geom_data =
      geometry->geometry.instances;

   struct mtl_buffer_range instance_range = mtl_buffer_from_device_address(
      device, instance_geom_data.data.deviceAddress);
   mtl_buffer *instance_buffer = instance_range.buffer;
   size_t instance_buffer_offset =
      instance_range.offset + range_info->primitiveOffset;

   /* If arrayOfPointers is true, flatten the array first */
   if (instance_geom_data.arrayOfPointers) {
      struct kk_bo *flat_bo = kk_flatten_instance_array_of_pointers(
         cmd, device, instance_buffer, instance_buffer_offset, instance_count);
      if (!flat_bo)
         return NULL;

      instance_buffer = flat_bo->map;
      instance_buffer_offset = 0u;
   }

   /* Buffer[2] (In): BLAS Lookup buffer.
    *
    * The conversion shader resolves Vulkan BLAS device addresses to Metal
    * resource IDs through this table.  Snapshot it into a command-buffer
    * owned allocation: the registry is device-global and mutates whenever a
    * BLAS is created or destroyed, so a shared device buffer would both
    * rewrite the contents that already-recorded builds depend on and, once
    * grown, invalidate the GPU address baked into those recordings. */
   uint32_t blas_lookup_count = kk_blas_registry_count(device);
   mtl_buffer *blas_lookup_buffer = NULL;
   if (blas_lookup_count > 0) {
      /* The registry can grow between sizing the allocation and filling it,
       * so allocate with headroom and only grow when a snapshot reports it
       * did not fit: truncating the table makes the conversion shader
       * silently fail to resolve that instance.  Growth is geometric, so the
       * common case allocates once and a handful of attempts covers any
       * realistic amount of concurrent registry churn.  Bound the retries
       * anyway so a thread creating acceleration structures in a tight loop
       * cannot spin here forever, and report it as a distinct failure since
       * losing the race is not an out-of-memory condition. */
      struct kk_bo *blas_lookup_bo = NULL;
      uint32_t capacity = 0u;
      uint32_t required = blas_lookup_count;

      for (uint32_t attempt = 0u; attempt < KK_BLAS_SNAPSHOT_MAX_ATTEMPTS;
           ++attempt) {
         if (capacity < required) {
            capacity = required + MAX2(required / 2u, 16u);
            blas_lookup_bo = kk_cmd_allocate_buffer(
               cmd, (size_t)capacity * sizeof(struct kk_blas_lookup_entry),
               256u);
            if (!blas_lookup_bo)
               return NULL;
         }

         if (kk_blas_registry_snapshot(device, blas_lookup_bo->cpu, capacity,
                                       &blas_lookup_count)) {
            blas_lookup_buffer = blas_lookup_bo->map;
            break;
         }

         required = blas_lookup_count;
      }

      if (blas_lookup_buffer == NULL) {
         mesa_loge("BLAS registry kept growing while snapshotting the "
                   "instance lookup table; giving up after %u attempts",
                   KK_BLAS_SNAPSHOT_MAX_ATTEMPTS);
         vk_command_buffer_set_error(&cmd->vk, VK_ERROR_UNKNOWN);
         return NULL;
      }
   }

   /* Buffer[1] (Out): MTLAccelerationStructureUserIDInstanceDescriptor buffer */
   size_t instance_descriptor_buffer_size =
      instance_count *
      mtl_sizeof_mtl_acceleration_structure_instance_descriptor();
   struct kk_bo *instance_descriptor_bo =
      kk_cmd_allocate_buffer(cmd, instance_descriptor_buffer_size, 256u);
   if (!instance_descriptor_bo)
      return NULL;

   /* Buffer[4] (Out): SBT offsets buffer (uint32_t array indexed by instance_id)
    * Allocate a device-owned buffer that will be stored in the TLAS structure.
    * Use SHARED storage so the compute shader can write to it. */
   metadata->sbt_offsets = kk_new_acceleration_structure_metadata_buffer(
      device, instance_count * sizeof(uint32_t));
   metadata->geometry_flags_addresses =
      kk_new_acceleration_structure_metadata_buffer(
         device, instance_count * sizeof(uint64_t));
   metadata->instance_flags = kk_new_acceleration_structure_metadata_buffer(
      device, instance_count * sizeof(uint8_t));
   metadata->blas_handles = kk_new_acceleration_structure_metadata_buffer(
      device, instance_count * sizeof(uint64_t));

   if (!metadata->sbt_offsets || !metadata->geometry_flags_addresses ||
       !metadata->instance_flags || !metadata->blas_handles) {
      vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
      kk_release_instance_metadata_buffers(device, metadata);
      return NULL;
   }

   struct FillMTLInstanceDescriptorsParam {
      uint32_t instance_count;
      uint32_t blas_address_lookup_count;
      uint64_t sbt_offsets_address;
      uint64_t geometry_flags_addresses_address;
      uint64_t instance_flags_address;
   } fill_params = {
      .instance_count = instance_count,
      .blas_address_lookup_count = blas_lookup_count,
      .sbt_offsets_address = mtl_buffer_get_gpu_address(metadata->sbt_offsets),
      .geometry_flags_addresses_address =
         mtl_buffer_get_gpu_address(metadata->geometry_flags_addresses),
      .instance_flags_address =
         mtl_buffer_get_gpu_address(metadata->instance_flags),
   };

   struct kk_bo *uniform_bo =
      kk_cmd_allocate_buffer(cmd, sizeof(fill_params), 256u);
   if (!uniform_bo) {
      kk_release_instance_metadata_buffers(device, metadata);
      return NULL;
   }

   memcpy(uniform_bo->cpu, &fill_params, sizeof(fill_params));

   /* Run the FillAccelerationStructureInstance metal shader. */
   mtl_compute_encoder *encoder = kk_compute_encoder(cmd);
   mtl_compute_pipeline_state *pipeline =
      kk_device_lib_pipeline(device, KK_LIB_FILL_ACC_STR_INSTANCE_DESCRIPTORS);
   mtl_compute_set_pipeline_state(encoder, pipeline);

   /* Buffer[0] (In): Instance buffer (may be flattened from previous dispatch) */
   kk_compute_set_buffer(cmd, instance_buffer, instance_buffer_offset, 0u);
   /* Buffer[1] (Out): MTLAccelerationStructureUserIDInstanceDescriptor buffer */
   kk_compute_set_buffer(cmd, instance_descriptor_bo->map, 0u, 1u);
   /* Buffer[2] (In): BLAS address lookup buffer */
   kk_compute_set_buffer(cmd, blas_lookup_buffer, 0u, 2u);
   /* Buffer[3] (In): MTLFillDescriptorsUniform buffer */
   kk_compute_set_buffer(cmd, uniform_bo->map, 0u, 3u);
   kk_compute_set_buffer(cmd, metadata->sbt_offsets, 0u, 4u);
   kk_compute_set_buffer(cmd, metadata->geometry_flags_addresses, 0u, 5u);
   kk_compute_set_buffer(cmd, metadata->instance_flags, 0u, 6u);
   kk_compute_set_buffer(cmd, metadata->blas_handles, 0u, 7u);
   kk_compute_set_buffer(cmd, tlas_header_buffer, 0u, 8u);

   uint32_t threadgroup_size = 64u;
   struct mtl_size grid_size = {
      .x = instance_count,
      .y = 1,
      .z = 1,
   };
   struct mtl_size local_size = {
      .x = threadgroup_size,
      .y = 1,
      .z = 1,
   };
   mtl_dispatch_threads(encoder, grid_size, local_size);

   /* Metal 4 records dispatches and acceleration-structure builds in the
    * same compute encoder.  The TLAS build consumes both the descriptors
    * written above and BLASes built earlier in this encoder, so make those
    * producers visible before encoding the TLAS build. */
   mtl_barrier_after_encoder_stages(
      encoder, MTL_STAGE_DISPATCH | MTL_STAGE_ACCELERATION_STRUCTURE,
      MTL_STAGE_DISPATCH | MTL_STAGE_BLIT | MTL_STAGE_ACCELERATION_STRUCTURE);
   kk_compute_restore_reserved_bindings(cmd);

   return instance_descriptor_bo;
}

static void
kk_cmd_build_top_level_acceleration_structure(
   struct kk_device *device, struct kk_cmd_buffer *cmd,
   const VkAccelerationStructureBuildGeometryInfoKHR *build_info,
   const VkAccelerationStructureBuildRangeInfoKHR *range_infos)
{
   assert(range_infos != NULL);
   assert(build_info->geometryCount == 1);
   uint32_t instance_count = range_infos->primitiveCount;
   VK_FROM_HANDLE(kk_acceleration_structure, accel_struct,
                  build_info->dstAccelerationStructure);

   struct kk_bo *instance_descriptor_bo = NULL;
   struct kk_instance_metadata_buffers metadata = {0};
   if (instance_count > 0) {
      instance_descriptor_bo = kk_prepare_instance_descriptors(
         device, cmd, build_info, range_infos, instance_count,
         accel_struct->header_buffer, &metadata);
   } else {
      /* Metal validates that this range is non-null even for instanceCount 0. */
      instance_descriptor_bo = kk_cmd_allocate_buffer(
         cmd, mtl_sizeof_mtl_acceleration_structure_instance_descriptor(), 256);
   }
   if (!instance_descriptor_bo)
      return;

   mtl_acceleration_structure_descriptor *instance_desc =
      kk_create_acceleration_structure_descriptor_tlas(
         device, build_info, NULL, range_infos, instance_descriptor_bo);
   if (!instance_desc) {
      /* kk_prepare_instance_descriptors already encoded the dispatch that
       * writes these buffers' addresses into the TLAS header, so they cannot
       * be released here. Retire them on the GPU timeline and point the header
       * away from them, along with the generation this build supersedes. */
      kk_retire_instance_metadata_buffers(cmd, &metadata);
      kk_acceleration_structure_retire_metadata_buffers(cmd, accel_struct);
      kk_cmd_clear_acceleration_structure_metadata(cmd, accel_struct);
      vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
      return;
   }

   mtl_acceleration_structure_encoder *encoder =
      kk_acceleration_structure_encoder(cmd);

   struct mtl_buffer_range scratch_range = mtl_buffer_from_device_address(
      device, build_info->scratchData.deviceAddress);
   mtl_buffer *scratch_buffer = scratch_range.buffer;
   uint64_t scratch_buffer_offset = scratch_range.offset;

   if (instance_count > 0) {
      /* The previous build's side tables may still be referenced by work this
       * or an earlier command buffer already encoded, so hand them to the
       * command buffer instead of accumulating them on the TLAS forever. */
      kk_acceleration_structure_retire_metadata_buffers(cmd, accel_struct);

      accel_struct->instance_sbt_offsets_buffer = metadata.sbt_offsets;
      accel_struct->instance_geom_flags_buffers =
         metadata.geometry_flags_addresses;
      accel_struct->instance_flags = metadata.instance_flags;
      accel_struct->instance_blas_handles_buffer = metadata.blas_handles;
      accel_struct->instance_count = instance_count;

      kk_acceleration_structure_track_metadata_buffer(accel_struct,
                                                      metadata.sbt_offsets);
      kk_acceleration_structure_track_metadata_buffer(
         accel_struct, metadata.geometry_flags_addresses);
      kk_acceleration_structure_track_metadata_buffer(accel_struct,
                                                      metadata.instance_flags);
      kk_acceleration_structure_track_metadata_buffer(accel_struct,
                                                      metadata.blas_handles);
   } else {
      kk_acceleration_structure_retire_metadata_buffers(cmd, accel_struct);

      accel_struct->instance_sbt_offsets_buffer = NULL;
      accel_struct->instance_geom_flags_buffers = NULL;
      accel_struct->instance_flags = NULL;
      accel_struct->instance_blas_handles_buffer = NULL;
      accel_struct->instance_count = 0;

      kk_cmd_write_u64(cmd,
                       accel_struct->header_address +
                          offsetof(struct acceleration_structure_header,
                                   sbt_offsets_buffer_address),
                       0);
      kk_cmd_write_u32(
         cmd,
         accel_struct->header_address +
            offsetof(struct acceleration_structure_header, instance_count),
         0);
      kk_cmd_write_u64(cmd,
                       accel_struct->header_address +
                          offsetof(struct acceleration_structure_header,
                                   instance_geom_flags_buffers_address),
                       0);
      kk_cmd_write_u64(cmd,
                       accel_struct->header_address +
                          offsetof(struct acceleration_structure_header,
                                   instance_flags_address),
                       0);
   }

   if (build_info->mode == VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR) {
      VK_FROM_HANDLE(kk_acceleration_structure, src_accel_struct,
                     build_info->srcAccelerationStructure);
      mtl_refit_acceleration_structure(
         encoder, (mtl_acceleration_structure *)src_accel_struct->mtl_handle,
         (mtl_acceleration_structure *)accel_struct->mtl_handle,
         (mtl_acceleration_structure_descriptor *)instance_desc, scratch_buffer,
         scratch_buffer_offset);
   } else {
      assert(build_info->mode ==
             VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR);
      mtl_build_acceleration_structure(
         encoder, (mtl_acceleration_structure *)accel_struct->mtl_handle,
         (mtl_acceleration_structure_descriptor *)instance_desc, scratch_buffer,
         scratch_buffer_offset);
   }
   mtl_release(instance_desc);

   /* Register TLAS in serialization map for potential lookups */
   /* Use header_address for consistency */
   VkDeviceAddress tlas_address = accel_struct->header_address;
   simple_mtx_lock(&device->as_serialization_lock);
   _mesa_hash_table_u64_insert(device->as_serialization_map, tlas_address,
                               accel_struct);
   simple_mtx_unlock(&device->as_serialization_lock);
}

VKAPI_ATTR void VKAPI_CALL
kk_GetAccelerationStructureBuildSizesKHR(
   VkDevice device, VkAccelerationStructureBuildTypeKHR buildType,
   const VkAccelerationStructureBuildGeometryInfoKHR *pBuildInfo,
   const uint32_t *pMaxPrimitiveCounts,
   VkAccelerationStructureBuildSizesInfoKHR *pSizeInfo)
{
   VK_FROM_HANDLE(kk_device, dev, device);

   /* accelerationStructureHostCommands is not exposed, so the caller may only
    * ask for device build sizes.  The sizes reported below always describe a
    * Metal device build. */
   assert(buildType != VK_ACCELERATION_STRUCTURE_BUILD_TYPE_HOST_KHR);

   struct mtl_acceleration_structure_descriptor *desc = NULL;

   switch (pBuildInfo->type) {
   case VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR:
      desc = kk_create_acceleration_structure_descriptor_tlas(
         dev, pBuildInfo, pMaxPrimitiveCounts, NULL, NULL);
      break;
   case VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR: {
      desc = kk_create_acceleration_structure_descriptor_blas(
         dev, pBuildInfo, pMaxPrimitiveCounts, NULL, NULL);
   } break;
   default:
      UNREACHABLE("Unsupported acceleration structure type");
      break;
   }
   if (!desc) {
      pSizeInfo->accelerationStructureSize = 0;
      pSizeInfo->buildScratchSize = 0;
      pSizeInfo->updateScratchSize = 0;
      return;
   }

   struct mtl_acceleration_structure_sizes sizes =
      mtl_calculate_acceleration_structure_sizes(dev->mtl_handle, desc);
   mtl_release(desc);
   pSizeInfo->accelerationStructureSize = sizes.acceleration_structure_size;
   /* Metal's scratch size can vary based on descriptor details (e.g., transform
    * buffer presence) that aren't known at size query time. Add 256 byte
    * padding and round up to 256 alignment as safety margin. */
   pSizeInfo->buildScratchSize =
      ALIGN_POT(sizes.build_scratch_buffer_size + 256, 256);
   /* Refit size can be 0 -- Metal can do this in place, so to be sure
    * we don't provide 0-sized buffers later on, take the max. */
   pSizeInfo->updateScratchSize =
      MAX2(ALIGN_POT(sizes.refit_scratch_buffer_size + 256, 256),
           pSizeInfo->buildScratchSize);
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdBuildAccelerationStructuresKHR(
   VkCommandBuffer commandBuffer, uint32_t infoCount,
   const VkAccelerationStructureBuildGeometryInfoKHR *pInfos,
   const VkAccelerationStructureBuildRangeInfoKHR *const *ppBuildRangeInfos)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);
   struct kk_device *device = kk_cmd_buffer_device(cmd);

   for (uint32_t i = 0; i < infoCount; i++) {
      const VkAccelerationStructureBuildGeometryInfoKHR *build_info =
         &pInfos[i];
      const VkAccelerationStructureBuildRangeInfoKHR *range_infos =
         ppBuildRangeInfos[i];

      switch (build_info->type) {
      case VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR:
         kk_cmd_build_top_level_acceleration_structure(device, cmd, build_info,
                                                       range_infos);
         break;
      case VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR: {
         kk_cmd_build_bottom_level_acceleration_structure(
            device, cmd, build_info, range_infos);
      } break;
      default:
         UNREACHABLE("Unsupported acceleration structure type");
      }

      if (vk_command_buffer_has_error(&cmd->vk))
         break;
   }

   // kk_enqueue_restore_state(commandBuffer);
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdCopyAccelerationStructureKHR(
   VkCommandBuffer commandBuffer,
   const VkCopyAccelerationStructureInfoKHR *pInfo)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);
   struct kk_device *device = kk_cmd_buffer_device(cmd);

   VK_FROM_HANDLE(kk_acceleration_structure, src_as, pInfo->src);
   VK_FROM_HANDLE(kk_acceleration_structure, dst_as, pInfo->dst);

   mtl_acceleration_structure_encoder *encoder =
      kk_acceleration_structure_encoder(cmd);

   switch (pInfo->mode) {
   case VK_COPY_ACCELERATION_STRUCTURE_MODE_CLONE_KHR:
      mtl_acceleration_structure_copy(encoder, src_as->mtl_handle,
                                      dst_as->mtl_handle);
      break;
   case VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR:
      mtl_acceleration_structure_copy_and_compact(encoder, src_as->mtl_handle,
                                                  dst_as->mtl_handle);
      break;
   default:
      UNREACHABLE("Unimplemented copy acceleration structure mode");
      break;
   }

   mtl_barrier_after_encoder_stages(
      encoder, MTL_STAGE_DISPATCH | MTL_STAGE_ACCELERATION_STRUCTURE,
      MTL_STAGE_BLIT);

   /* Copy metadata that isn't part of the Metal acceleration structure.
    *
    * Clone every side table first and only record the header writes once all
    * of them succeeded: a partial clone would leave the destination header
    * advertising a non-zero count next to a null side table pointer, which the
    * generated shaders dereference unconditionally on every hit. Every field
    * is overwritten unconditionally so the destination cannot keep a stale
    * buffer from its own previous build either. */
   simple_mtx_lock(&device->as_serialization_lock);

   /* The destination's previous side tables may still be referenced by work
    * already encoded, so hand them to the command buffer rather than keeping
    * every generation alive for the lifetime of the acceleration structure. */
   kk_acceleration_structure_retire_metadata_buffers(cmd, dst_as);
   dst_as->geometry_flags_buffer = NULL;
   dst_as->instance_blas_handles_buffer = NULL;
   dst_as->instance_sbt_offsets_buffer = NULL;
   dst_as->instance_geom_flags_buffers = NULL;
   dst_as->instance_flags = NULL;

   const uint32_t geometry_count =
      src_as->geometry_flags_buffer ? src_as->geometry_count : 0u;
   const uint32_t instance_count = src_as->instance_count;
   mtl_compute_encoder *copy_encoder = (mtl_compute_encoder *)encoder;

   mtl_buffer *geometry_flags_buffer =
      kk_clone_acceleration_structure_metadata_buffer(
         device, copy_encoder, dst_as, src_as->geometry_flags_buffer, 0,
         (size_t)geometry_count * sizeof(uint8_t));
   mtl_buffer *blas_handles_buffer =
      kk_clone_acceleration_structure_metadata_buffer(
         device, copy_encoder, dst_as, src_as->instance_blas_handles_buffer, 0,
         (size_t)instance_count * sizeof(uint64_t));
   mtl_buffer *sbt_offsets_buffer =
      kk_clone_acceleration_structure_metadata_buffer(
         device, copy_encoder, dst_as, src_as->instance_sbt_offsets_buffer, 0,
         (size_t)instance_count * sizeof(uint32_t));
   mtl_buffer *geom_flags_buffers =
      kk_clone_acceleration_structure_metadata_buffer(
         device, copy_encoder, dst_as, src_as->instance_geom_flags_buffers, 0,
         (size_t)instance_count * sizeof(uint64_t));
   mtl_buffer *instance_flags_buffer =
      kk_clone_acceleration_structure_metadata_buffer(
         device, copy_encoder, dst_as, src_as->instance_flags, 0,
         (size_t)instance_count * sizeof(uint8_t));

   const bool clone_failed =
      (geometry_count > 0 && !geometry_flags_buffer) ||
      (instance_count > 0 &&
       ((src_as->instance_blas_handles_buffer && !blas_handles_buffer) ||
        (src_as->instance_sbt_offsets_buffer && !sbt_offsets_buffer) ||
        (src_as->instance_geom_flags_buffers && !geom_flags_buffers) ||
        (src_as->instance_flags && !instance_flags_buffer)));

   if (clone_failed) {
      kk_cmd_clear_acceleration_structure_metadata(cmd, dst_as);
      simple_mtx_unlock(&device->as_serialization_lock);
      vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
      return;
   }

   dst_as->geometry_count = geometry_count;
   dst_as->geometry_flags_buffer = geometry_flags_buffer;
   dst_as->instance_count = instance_count;
   dst_as->instance_blas_handles_buffer = blas_handles_buffer;
   dst_as->instance_sbt_offsets_buffer = sbt_offsets_buffer;
   dst_as->instance_geom_flags_buffers = geom_flags_buffers;
   dst_as->instance_flags = instance_flags_buffer;

   kk_cmd_write_u32(
      cmd,
      dst_as->header_address +
         offsetof(struct acceleration_structure_header, geometry_count),
      geometry_count);
   kk_cmd_write_u64(
      cmd,
      dst_as->header_address + offsetof(struct acceleration_structure_header,
                                        geometry_flags_buffer_address),
      geometry_flags_buffer ? mtl_buffer_get_gpu_address(geometry_flags_buffer)
                            : 0);

   kk_cmd_write_u32(
      cmd,
      dst_as->header_address +
         offsetof(struct acceleration_structure_header, instance_count),
      instance_count);
   kk_cmd_write_u64(
      cmd,
      dst_as->header_address + offsetof(struct acceleration_structure_header,
                                        sbt_offsets_buffer_address),
      sbt_offsets_buffer ? mtl_buffer_get_gpu_address(sbt_offsets_buffer) : 0);
   kk_cmd_write_u64(
      cmd,
      dst_as->header_address + offsetof(struct acceleration_structure_header,
                                        instance_geom_flags_buffers_address),
      geom_flags_buffers ? mtl_buffer_get_gpu_address(geom_flags_buffers) : 0);
   kk_cmd_write_u64(
      cmd,
      dst_as->header_address +
         offsetof(struct acceleration_structure_header, instance_flags_address),
      instance_flags_buffer ? mtl_buffer_get_gpu_address(instance_flags_buffer)
                            : 0);

   simple_mtx_unlock(&device->as_serialization_lock);

   mtl_barrier_after_encoder_stages(
      encoder, MTL_STAGE_BLIT | MTL_STAGE_ACCELERATION_STRUCTURE,
      MTL_STAGE_DISPATCH | MTL_STAGE_ACCELERATION_STRUCTURE);

   /* Register destination in serialization map */
   simple_mtx_lock(&device->as_serialization_lock);
   _mesa_hash_table_u64_insert(device->as_serialization_map,
                               dst_as->header_address, dst_as);
   simple_mtx_unlock(&device->as_serialization_lock);
}

/* Layout of the blob written by vkCmdCopyAccelerationStructureToMemoryKHR.
 * Based on the header described:
 * https://registry.khronos.org/vulkan/specs/latest/man/html/vkCmdCopyAccelerationStructureToMemoryKHR.html
 *
 *   [0]                    driver UUID
 *   [16]                   Metal device compatibility UUID
 *   [32]                   uint64_t serialized size
 *   [40]                   uint64_t deserialized size
 *   [48]                   uint64_t instance count (TLAS)
 *   [blas_handles_offset]  uint64_t BLAS handle per instance (TLAS)
 *   [geometry_count_offset]uint64_t geometry count (BLAS)
 *   [geometry_flags_offset]uint8_t geometry flags per geometry (BLAS)
 *   [as_data_offset]       opaque acceleration structure payload
 */
struct kk_as_serialization_layout {
   size_t instance_count;
   size_t geometry_count;
   size_t blas_handles_offset;
   size_t geometry_count_offset;
   size_t geometry_flags_offset;
   size_t as_data_offset;
   size_t as_data_size;
   size_t total_size;
};

static struct kk_as_serialization_layout
kk_as_serialization_layout(const struct kk_acceleration_structure *as)
{
   struct kk_as_serialization_layout layout = {
      .instance_count = as->instance_count,
      .geometry_count = as->geometry_count,
      .as_data_size = as->vk.size,
   };

   layout.blas_handles_offset = 2u * VK_UUID_SIZE + 3u * sizeof(uint64_t);
   layout.geometry_count_offset =
      layout.blas_handles_offset + layout.instance_count * sizeof(uint64_t);
   layout.geometry_flags_offset =
      layout.geometry_count_offset + sizeof(uint64_t);
   layout.as_data_offset =
      layout.geometry_flags_offset + layout.geometry_count * sizeof(uint8_t);
   layout.total_size = layout.as_data_offset + layout.as_data_size;

   return layout;
}

static size_t
GetSerializedAccelerationStructureSize(struct kk_device *device,
                                       struct kk_acceleration_structure *as)
{
   return kk_as_serialization_layout(as).total_size;
}

/* Fills the host-known part of the serialized blob, i.e. everything below
 * layout->as_data_offset.  The BLAS handle and geometry flag arrays are left
 * zeroed: those live in Metal buffers that the GPU writes, so they are copied
 * on the GPU timeline instead.  The opaque payload is not staged at all; it is
 * zeroed straight into the destination by a GPU fill. */
static void
FillSerializedAccelerationStructureData(
   struct kk_device *device, struct kk_acceleration_structure *as,
   const struct kk_as_serialization_layout *layout, void *p_dst_data)
{
   uint8_t *dst = p_dst_data;
   uint64_t serialized_size = layout->total_size;
   uint64_t deserialized_size = as->vk.size;

   struct kk_instance *instance =
      (struct kk_instance *)device->vk.physical->instance;
   const struct {
      uint64_t registry_id;
      uint64_t pad;
   } accel_struct_compat = {
      .registry_id = mtl_device_get_registry_id(device->mtl_handle),
   };
   STATIC_ASSERT(sizeof(accel_struct_compat) == VK_UUID_SIZE);

   memset(dst, 0, layout->as_data_offset);

   memcpy(dst, instance->driver_build_sha, VK_UUID_SIZE);
   memcpy(dst + VK_UUID_SIZE, &accel_struct_compat, VK_UUID_SIZE);
   memcpy(dst + 2u * VK_UUID_SIZE, &serialized_size, sizeof(uint64_t));
   memcpy(dst + 2u * VK_UUID_SIZE + sizeof(uint64_t), &deserialized_size,
          sizeof(uint64_t));

   uint64_t instance_count = layout->instance_count;
   memcpy(dst + 2u * VK_UUID_SIZE + 2u * sizeof(uint64_t), &instance_count,
          sizeof(uint64_t));

   uint64_t geometry_count = layout->geometry_count;
   memcpy(dst + layout->geometry_count_offset, &geometry_count,
          sizeof(uint64_t));

   /* Metal's internal acceleration structure format is opaque, so the payload
    * region stays zeroed; in-session deserialization clones the Metal
    * acceleration structure directly instead. */
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdCopyAccelerationStructureToMemoryKHR(
   VkCommandBuffer commandBuffer,
   const VkCopyAccelerationStructureToMemoryInfoKHR *pInfo)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);
   struct kk_device *device = kk_cmd_buffer_device(cmd);
   VK_FROM_HANDLE(kk_acceleration_structure, accel, pInfo->src);

   /*
    * WORKAROUND: Metal does not support true AS serialization, so
    * we serialize the AS manually for possible AS copy
    * for deserialization later on. Seems like Vulkan is okay with us
    * keeping the AS alive per-session, and doesn't have to be persistent
    * between runs.
    */

   const struct kk_as_serialization_layout layout =
      kk_as_serialization_layout(accel);

   /* Only the region below as_data_offset is produced on the host.  The
    * payload is opaque to us and is zeroed directly in the destination, so it
    * never needs a host-visible staging allocation of the full AS size. */
   struct kk_bo *staging_buffer =
      kk_cmd_allocate_buffer(cmd, layout.as_data_offset, 256u);
   if (!staging_buffer)
      return;

   FillSerializedAccelerationStructureData(device, accel, &layout,
                                           staging_buffer->cpu);

   struct mtl_buffer_range dst_range =
      mtl_buffer_from_device_address(device, pInfo->dst.deviceAddress);
   mtl_buffer *dst_buffer = dst_range.buffer;
   size_t dst_offset = dst_range.offset;
   if (!dst_buffer) {
      mesa_loge("Failed to find buffer for serialized AS at address 0x%llx",
                (unsigned long long)pInfo->dst.deviceAddress);
      return;
   }

   mtl_blit_encoder *encoder = kk_blit_encoder(cmd);

   /* The BLAS handle table is produced by the FillMTLInstanceDescriptors
    * dispatch of the TLAS build, which may have been encoded just above. */
   mtl_barrier_after_encoder_stages(
      encoder,
      MTL_STAGE_DISPATCH | MTL_STAGE_BLIT | MTL_STAGE_ACCELERATION_STRUCTURE,
      MTL_STAGE_BLIT);

   /* The regions are disjoint, so the order of these copies does not matter.
    * Anything the GPU owns is copied from its Metal buffer rather than read
    * back on the CPU while recording. */
   mtl_copy_from_buffer_to_buffer(encoder, staging_buffer->map, 0, dst_buffer,
                                  dst_offset, layout.blas_handles_offset);

   size_t handles_size = layout.instance_count * sizeof(uint64_t);
   if (handles_size > 0) {
      mtl_buffer *handles_src = accel->instance_blas_handles_buffer
                                   ? accel->instance_blas_handles_buffer
                                   : staging_buffer->map;
      size_t handles_src_offset =
         accel->instance_blas_handles_buffer ? 0 : layout.blas_handles_offset;
      mtl_copy_from_buffer_to_buffer(
         encoder, handles_src, handles_src_offset, dst_buffer,
         dst_offset + layout.blas_handles_offset, handles_size);
   }

   mtl_copy_from_buffer_to_buffer(
      encoder, staging_buffer->map, layout.geometry_count_offset, dst_buffer,
      dst_offset + layout.geometry_count_offset, sizeof(uint64_t));

   size_t flags_size = layout.geometry_count * sizeof(uint8_t);
   if (flags_size > 0) {
      mtl_buffer *flags_src = accel->geometry_flags_buffer
                                 ? accel->geometry_flags_buffer
                                 : staging_buffer->map;
      size_t flags_src_offset =
         accel->geometry_flags_buffer ? 0 : layout.geometry_flags_offset;
      mtl_copy_from_buffer_to_buffer(
         encoder, flags_src, flags_src_offset, dst_buffer,
         dst_offset + layout.geometry_flags_offset, flags_size);
   }

   if (layout.as_data_size > 0) {
      mtl_fill_buffer(encoder, dst_buffer, dst_offset + layout.as_data_offset,
                      layout.as_data_size, 0u);
   }

   mtl_barrier_after_encoder_stages(
      encoder, MTL_STAGE_BLIT,
      MTL_STAGE_DISPATCH | MTL_STAGE_BLIT | MTL_STAGE_ACCELERATION_STRUCTURE);

   /* The entry is keyed on an address the destination VkBuffer owns, so it has
    * to die with that buffer. Flag the buffer rather than sweeping the whole
    * map on every vkDestroyBuffer. */
   simple_mtx_lock(&device->buffer_addr_lock);
   struct kk_buffer *dst_vk_buffer =
      kk_buffer_get_buffer_from_device_address_no_lock(
         device, pInfo->dst.deviceAddress);
   if (dst_vk_buffer)
      dst_vk_buffer->holds_serialized_as = true;
   simple_mtx_unlock(&device->buffer_addr_lock);

   simple_mtx_lock(&device->as_serialization_lock);
   _mesa_hash_table_u64_insert(device->as_serialization_map,
                               pInfo->dst.deviceAddress, accel);
   simple_mtx_unlock(&device->as_serialization_lock);
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdCopyMemoryToAccelerationStructureKHR(
   VkCommandBuffer commandBuffer,
   const VkCopyMemoryToAccelerationStructureInfoKHR *pInfo)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);
   struct kk_device *device = kk_cmd_buffer_device(cmd);
   VK_FROM_HANDLE(kk_acceleration_structure, dst_accel, pInfo->dst);

   /*
    * WORKAROUND: Metal does not support true AS serialization, so we need to
    * manually copy the serialized data into the destination AS. This means we
    * can only deserialize AS that were serialized in the same session.
    */

   /* Get the serialized buffer from the device address */
   struct mtl_buffer_range src_range =
      mtl_buffer_from_device_address(device, pInfo->src.deviceAddress);

   if (!src_range.buffer) {
      mesa_loge("Failed to find buffer for serialized AS at address 0x%llx",
                (unsigned long long)pInfo->src.deviceAddress);
      return;
   }

   /* The blob layout depends on the counts the serializer wrote, and the blob
    * itself only exists on the GPU timeline.  Recover the layout from the
    * source acceleration structure instead, which the same-session
    * limitation already requires to still be live: the payload clone below
    * reads it too.  That keeps the whole restore on the GPU timeline instead
    * of reading the serialized buffer back on the CPU while recording.
    *
    * vkDestroyAccelerationStructureKHR is not externally synchronized against
    * command recording and purges the map under the same lock before freeing
    * the object, so the lock is held for as long as src_accel is dereferenced
    * rather than just across the lookup. */
   simple_mtx_lock(&device->as_serialization_lock);
   struct kk_acceleration_structure *src_accel = _mesa_hash_table_u64_search(
      device->as_serialization_map, pInfo->src.deviceAddress);

   if (!src_accel) {
      simple_mtx_unlock(&device->as_serialization_lock);
      /* Metal does not support true cross-session serialization, and without
       * the source acceleration structure there is no way to lay out the
       * blob. */
      mesa_logw(
         "Attempting to deserialize AS that wasn't serialized in this session");
      mesa_logw(
         "Metal does not support true AS serialization - geometry data will be missing");
      return;
   }

   const struct kk_as_serialization_layout layout =
      kk_as_serialization_layout(src_accel);

   /* Same as the clone path: retire whatever the destination held before so
    * repeated deserialization into one acceleration structure does not
    * accumulate buffers and residency entries. */
   kk_acceleration_structure_retire_metadata_buffers(cmd, dst_accel);
   dst_accel->geometry_flags_buffer = NULL;
   dst_accel->instance_blas_handles_buffer = NULL;
   dst_accel->instance_sbt_offsets_buffer = NULL;
   dst_accel->instance_geom_flags_buffers = NULL;
   dst_accel->instance_flags = NULL;

   mtl_blit_encoder *blit = kk_blit_encoder(cmd);

   dst_accel->instance_count = (uint32_t)layout.instance_count;
   dst_accel->geometry_count = (uint32_t)layout.geometry_count;

   /* Restore the BLAS handle table for a TLAS */
   size_t handles_size = layout.instance_count * sizeof(uint64_t);
   if (handles_size > 0) {
      dst_accel->instance_blas_handles_buffer =
         kk_new_acceleration_structure_metadata_buffer(device, handles_size);

      if (!dst_accel->instance_blas_handles_buffer) {
         kk_cmd_clear_acceleration_structure_metadata(cmd, dst_accel);
         simple_mtx_unlock(&device->as_serialization_lock);
         vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
         return;
      }

      kk_acceleration_structure_track_metadata_buffer(
         dst_accel, dst_accel->instance_blas_handles_buffer);
      mtl_copy_from_buffer_to_buffer(
         blit, src_range.buffer, src_range.offset + layout.blas_handles_offset,
         dst_accel->instance_blas_handles_buffer, 0, handles_size);
   } else {
      dst_accel->instance_blas_handles_buffer = NULL;
   }

   kk_cmd_write_u32(
      cmd,
      dst_accel->header_address +
         offsetof(struct acceleration_structure_header, instance_count),
      dst_accel->instance_count);

   /* Restore the geometry flags for a BLAS */
   size_t flags_size = layout.geometry_count * sizeof(uint8_t);
   if (flags_size > 0) {
      dst_accel->geometry_flags_buffer =
         kk_new_acceleration_structure_metadata_buffer(device, flags_size);

      if (!dst_accel->geometry_flags_buffer) {
         kk_cmd_clear_acceleration_structure_metadata(cmd, dst_accel);
         simple_mtx_unlock(&device->as_serialization_lock);
         vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
         return;
      }

      kk_acceleration_structure_track_metadata_buffer(
         dst_accel, dst_accel->geometry_flags_buffer);
      mtl_copy_from_buffer_to_buffer(
         blit, src_range.buffer,
         src_range.offset + layout.geometry_flags_offset,
         dst_accel->geometry_flags_buffer, 0, flags_size);

      kk_cmd_write_u64(
         cmd,
         dst_accel->header_address +
            offsetof(struct acceleration_structure_header,
                     geometry_flags_buffer_address),
         mtl_buffer_get_gpu_address(dst_accel->geometry_flags_buffer));
   } else {
      dst_accel->geometry_flags_buffer = NULL;
      kk_cmd_write_u64(cmd,
                       dst_accel->header_address +
                          offsetof(struct acceleration_structure_header,
                                   geometry_flags_buffer_address),
                       0);
   }

   kk_cmd_write_u32(
      cmd,
      dst_accel->header_address +
         offsetof(struct acceleration_structure_header, geometry_count),
      dst_accel->geometry_count);

   /* The serialized blob only carries the BLAS handle table and the geometry
    * flags. The remaining TLAS side tables are dereferenced unconditionally by
    * the generated shaders, so restore them from the source acceleration
    * structure the same way the clone path does. The same-session limitation
    * already requires it to be live, and the copies stay on the GPU timeline.
    *
    * Clone all three before recording any header write: a partial clone would
    * otherwise leave the header advertising instance_count > 0 with null side
    * table pointers. */
   mtl_buffer *sbt_offsets_buffer =
      kk_clone_acceleration_structure_metadata_buffer(
         device, blit, dst_accel, src_accel->instance_sbt_offsets_buffer, 0,
         layout.instance_count * sizeof(uint32_t));
   mtl_buffer *geom_flags_buffers =
      kk_clone_acceleration_structure_metadata_buffer(
         device, blit, dst_accel, src_accel->instance_geom_flags_buffers, 0,
         layout.instance_count * sizeof(uint64_t));
   mtl_buffer *instance_flags_buffer =
      kk_clone_acceleration_structure_metadata_buffer(
         device, blit, dst_accel, src_accel->instance_flags, 0,
         layout.instance_count * sizeof(uint8_t));

   if (layout.instance_count > 0 &&
       ((src_accel->instance_sbt_offsets_buffer && !sbt_offsets_buffer) ||
        (src_accel->instance_geom_flags_buffers && !geom_flags_buffers) ||
        (src_accel->instance_flags && !instance_flags_buffer))) {
      kk_cmd_clear_acceleration_structure_metadata(cmd, dst_accel);
      simple_mtx_unlock(&device->as_serialization_lock);
      vk_command_buffer_set_error(&cmd->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
      return;
   }

   dst_accel->instance_sbt_offsets_buffer = sbt_offsets_buffer;
   dst_accel->instance_geom_flags_buffers = geom_flags_buffers;
   dst_accel->instance_flags = instance_flags_buffer;

   kk_cmd_write_u64(
      cmd,
      dst_accel->header_address + offsetof(struct acceleration_structure_header,
                                           sbt_offsets_buffer_address),
      sbt_offsets_buffer ? mtl_buffer_get_gpu_address(sbt_offsets_buffer) : 0);

   kk_cmd_write_u64(
      cmd,
      dst_accel->header_address + offsetof(struct acceleration_structure_header,
                                           instance_geom_flags_buffers_address),
      geom_flags_buffers ? mtl_buffer_get_gpu_address(geom_flags_buffers) : 0);

   kk_cmd_write_u64(
      cmd,
      dst_accel->header_address +
         offsetof(struct acceleration_structure_header, instance_flags_address),
      instance_flags_buffer ? mtl_buffer_get_gpu_address(instance_flags_buffer)
                            : 0);

   /* In-session deserialization: clone the Metal AS data */
   mtl_acceleration_structure_encoder *encoder =
      kk_acceleration_structure_encoder(cmd);
   mtl_acceleration_structure_copy(encoder, src_accel->mtl_handle,
                                   dst_accel->mtl_handle);

   /* Register destination AS in serialization map */
   _mesa_hash_table_u64_insert(device->as_serialization_map,
                               dst_accel->header_address, dst_accel);
   simple_mtx_unlock(&device->as_serialization_lock);

   mtl_barrier_after_encoder_stages(
      encoder, MTL_STAGE_BLIT | MTL_STAGE_ACCELERATION_STRUCTURE,
      MTL_STAGE_DISPATCH | MTL_STAGE_BLIT | MTL_STAGE_ACCELERATION_STRUCTURE);
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdWriteAccelerationStructuresPropertiesKHR(
   VkCommandBuffer commandBuffer, uint32_t accelerationStructureCount,
   const VkAccelerationStructureKHR *pAccelerationStructures,
   VkQueryType queryType, VkQueryPool queryPool, uint32_t firstQuery)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);
   VK_FROM_HANDLE(kk_query_pool, pool, queryPool);
   struct kk_device *device = kk_cmd_buffer_device(cmd);
   mtl_buffer *query_buffer = pool->bo->map;

   for (uint32_t i = 0; i < accelerationStructureCount; i++) {
      VK_FROM_HANDLE(kk_acceleration_structure, accel,
                     pAccelerationStructures[i]);
      uint32_t query = firstQuery + i;

      switch (queryType) {
      case VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR: {
         mtl_acceleration_structure_encoder *encoder =
            kk_acceleration_structure_encoder(cmd);

         /* Write compacted size to the query result location */
         uint64_t query_offset =
            kk_query_report_addr(device, pool, query) - pool->bo->gpu;
         mtl_acceleration_structure_write_compacted_size(
            encoder, accel->mtl_handle, query_buffer, query_offset);

         /* Mark query as available */
         uint64_t available_addr = kk_query_available_addr(pool, query);
         kk_cmd_write_u32(cmd, available_addr, 1);
      } break;
      case VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SIZE_KHR: {
         uint64_t property_size = accel->vk.size;

         /* Write size to the query result location */
         uint64_t report_addr = kk_query_report_addr(device, pool, query);
         kk_cmd_write_u64(cmd, report_addr, property_size);

         /* Mark query as available */
         uint64_t available_addr = kk_query_available_addr(pool, query);
         kk_cmd_write_u32(cmd, available_addr, 1);
      } break;
      case VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SERIALIZATION_BOTTOM_LEVEL_POINTERS_KHR: {
         /* Our serialization format stores one BLAS handle for each TLAS
          * instance, so report the same count written by serialization. */
         uint64_t pointer_count = accel->instance_count;
         uint64_t report_addr = kk_query_report_addr(device, pool, query);
         kk_cmd_write_u64(cmd, report_addr, pointer_count);

         uint64_t available_addr = kk_query_available_addr(pool, query);
         kk_cmd_write_u32(cmd, available_addr, 1);
      } break;
      case VK_QUERY_TYPE_ACCELERATION_STRUCTURE_SERIALIZATION_SIZE_KHR: {
         /* Calculate serialization size */
         uint64_t serialization_size =
            (uint64_t)GetSerializedAccelerationStructureSize(device, accel);

         /* Write serialization size to the query result location */
         uint64_t report_addr = kk_query_report_addr(device, pool, query);
         kk_cmd_write_u64(cmd, report_addr, serialization_size);

         /* Mark query as available */
         uint64_t available_addr = kk_query_available_addr(pool, query);
         kk_cmd_write_u32(cmd, available_addr, 1);
      } break;
      default:
         UNREACHABLE(
            "Unimplemented query type for acceleration structure properties");
         break;
      }
   }
}
