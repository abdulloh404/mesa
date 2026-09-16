/*
 * Copyright © 2021 Bas Nieuwenhuizen
 * Copyright © 2023 Valve Corporation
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

#include "vk_acceleration_structure.h"

#include "vk_alloc.h"
#include "vk_common_entrypoints.h"
#include "vk_device.h"
#include "vk_command_buffer.h"
#include "vk_log.h"
#include "vk_pipeline.h"
#include "vk_meta.h"
#include "vk_shader.h"

#include "bvh/vk_bvh_defines.h"

#include "util/u_string.h"

static const uint32_t leaf_spv[] = {
#include "bvh/leaf.spv.h"
};

static const uint32_t morton64_spv[] = {
#include "bvh/morton_sort_64.spv.h"
};

static const uint32_t morton32_spv[] = {
#include "bvh/morton_sort_32.spv.h"
};

static const uint32_t pair_triangles_spv[] = {
#include "bvh/pair_triangles.spv.h"
};

static const uint32_t id_prefix_sum_spv[] = {
#include "bvh/id_prefix_sum.spv.h"
};

static const uint32_t lbvh_main_spv[] = {
#include "bvh/lbvh_main.spv.h"
};

static const uint32_t lbvh_generate_ir_spv[] = {
#include "bvh/lbvh_generate_ir.spv.h"
};

static const uint32_t ploc_spv[] = {
#include "bvh/ploc_internal.spv.h"
};

static const uint32_t hploc_spv[] = {
#include "bvh/hploc_internal.spv.h"
};

static const uint32_t topdown_taskpool_spv[] = {
#include "bvh/topdown_taskpool.spv.h"
};

void
vk_bvh_build_barrier_compute_to_compute(VkCommandBuffer commandBuffer, bool indirect_dst)
{
  VK_FROM_HANDLE(vk_command_buffer, cmd_buffer, commandBuffer);
  const struct vk_device_dispatch_table *disp =
    &cmd_buffer->base.device->dispatch_table;

  VkMemoryBarrier2 barrier = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
      .srcAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
      .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT,
   };
   if (indirect_dst) {
      barrier.dstStageMask |= VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT;
      barrier.dstAccessMask |= VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT_KHR;
   }

   VkDependencyInfo dep = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .memoryBarrierCount = 1,
      .pMemoryBarriers = &barrier,
   };
   disp->CmdPipelineBarrier2(commandBuffer, &dep);
}

void
vk_bvh_build_barrier_transfer_to_compute(VkCommandBuffer commandBuffer)
{
  VK_FROM_HANDLE(vk_command_buffer, cmd_buffer, commandBuffer);
  const struct vk_device_dispatch_table *disp =
    &cmd_buffer->base.device->dispatch_table;

   VkDependencyInfo dep = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .memoryBarrierCount = 1,
      .pMemoryBarriers = &(VkMemoryBarrier2){
         .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
         .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT,
         .srcAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT,
         .dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT,
      },
   };
   disp->CmdPipelineBarrier2(commandBuffer, &dep);
}

void
vk_bvh_build_barrier_compute_to_host(VkCommandBuffer commandBuffer)
{
  VK_FROM_HANDLE(vk_command_buffer, cmd_buffer, commandBuffer);
  const struct vk_device_dispatch_table *disp =
    &cmd_buffer->base.device->dispatch_table;

   VkDependencyInfo dep = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .memoryBarrierCount = 1,
      .pMemoryBarriers = &(VkMemoryBarrier2){
         .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
         .srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
         .srcAccessMask = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT,
         .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
         .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT | VK_ACCESS_2_HOST_WRITE_BIT,
      },
   };
   disp->CmdPipelineBarrier2(commandBuffer, &dep);
}

VKAPI_ATTR VkResult VKAPI_CALL
vk_common_CreateAccelerationStructureKHR(VkDevice _device,
                                         const VkAccelerationStructureCreateInfoKHR *pCreateInfo,
                                         const VkAllocationCallbacks *pAllocator,
                                         VkAccelerationStructureKHR *pAccelerationStructure)
{
   VK_FROM_HANDLE(vk_device, device, _device);
   VK_FROM_HANDLE(vk_buffer, buffer, pCreateInfo->buffer);

   struct vk_acceleration_structure *accel_struct = vk_object_zalloc(
      device, pAllocator, sizeof(struct vk_acceleration_structure),
      VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR);

   if (!accel_struct)
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

   accel_struct->buffer = buffer;
   accel_struct->offset = pCreateInfo->offset;
   accel_struct->size = pCreateInfo->size;

   if (pCreateInfo->deviceAddress &&
       vk_acceleration_structure_get_va(accel_struct) != pCreateInfo->deviceAddress)
      return vk_error(device, VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS);

   *pAccelerationStructure = vk_acceleration_structure_to_handle(accel_struct);
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
vk_common_CreateAccelerationStructure2KHR(VkDevice _device,
                                          const VkAccelerationStructureCreateInfo2KHR *pCreateInfo,
                                          const VkAllocationCallbacks *pAllocator,
                                          VkAccelerationStructureKHR *pAccelerationStructure)
{
   VK_FROM_HANDLE(vk_device, device, _device);

   struct vk_acceleration_structure *accel_struct = vk_object_zalloc(
      device, pAllocator, sizeof(struct vk_acceleration_structure),
      VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR);

   if (!accel_struct)
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

   accel_struct->addr = pCreateInfo->addressRange.address;
   accel_struct->size = pCreateInfo->addressRange.size;

   *pAccelerationStructure = vk_acceleration_structure_to_handle(accel_struct);
   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
vk_common_DestroyAccelerationStructureKHR(VkDevice _device,
                                     VkAccelerationStructureKHR accelerationStructure,
                                     const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(vk_device, device, _device);
   VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, accelerationStructure);

   if (!accel_struct)
      return;

   vk_object_free(device, pAllocator, accel_struct);
}

VKAPI_ATTR VkDeviceAddress VKAPI_CALL
vk_common_GetAccelerationStructureDeviceAddressKHR(
   VkDevice _device, const VkAccelerationStructureDeviceAddressInfoKHR *pInfo)
{
   VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, pInfo->accelerationStructure);
   return vk_acceleration_structure_get_va(accel_struct);
}

static void
vk_acceleration_structure_build_state_init(struct vk_acceleration_structure_build_state *state,
                                           struct vk_device *device, uint32_t leaf_count,
                                           const VkAccelerationStructureBuildGeometryInfoKHR *build_info,
                                           const struct vk_acceleration_structure_build_args *args)
{
   state->build_info = build_info;
   state->leaf_node_count = leaf_count;
   state->internal_node_count = MAX2(leaf_count, 2) - 1;

   if (leaf_count <= 4)
      state->config.internal_type = VK_INTERNAL_BUILD_TYPE_LBVH;
   else if (build_info->type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR)
      state->config.internal_type = VK_INTERNAL_BUILD_TYPE_PLOC;
   else if (!(build_info->flags & VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR) &&
            !(build_info->flags & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR))
      state->config.internal_type = VK_INTERNAL_BUILD_TYPE_PLOC;
   else
      state->config.internal_type = VK_INTERNAL_BUILD_TYPE_LBVH;

   if (build_info->mode == VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR &&
       build_info->type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR && args->has_update)
      state->config.internal_type = VK_INTERNAL_BUILD_TYPE_UPDATE;

   if ((build_info->flags & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR) &&
       build_info->type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR && args->has_update)
      state->config.updateable = true;

   if (device->as_build_ops->get_build_config)
      device->as_build_ops->get_build_config(vk_device_to_handle(device), state);

   /* Triangle splitting (top-down builder): keep the driver-requested
    * budget only for builds splitting can handle.  Duplicated refs mean
    * any-hit can fire more than once per triangle, so any geometry with
    * NO_DUPLICATE_ANY_HIT_INVOCATION disables it; clipped leaf AABBs
    * cannot be refit, so ALLOW_UPDATE disables it too. */
   uint32_t split_pct = state->config.split_budget_percent;
   if (state->config.internal_type != VK_INTERNAL_BUILD_TYPE_TOPDOWN ||
       build_info->type != VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR ||
       vk_get_as_geometry_type(build_info) != VK_GEOMETRY_TYPE_TRIANGLES_KHR ||
       (build_info->flags & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR))
      split_pct = 0;
   for (uint32_t i = 0; split_pct > 0 && i < build_info->geometryCount; ++i) {
      const VkAccelerationStructureGeometryKHR *geom =
         build_info->pGeometries ? &build_info->pGeometries[i] : build_info->ppGeometries[i];
      if (geom->flags & VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR)
         split_pct = 0;
   }
   state->split_leaf_budget = (uint32_t)((uint64_t)leaf_count * split_pct / 100);
   state->max_leaf_node_count = leaf_count + state->split_leaf_budget;
   state->internal_node_count = MAX2(state->max_leaf_node_count, 2) - 1;

   if (state->config.updateable)
      state->config.build_flags |= VK_BUILD_FLAG_ALWAYS_ACTIVE;
   if (args->propagate_cull_flags)
      state->config.build_flags |= VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS;
   if (state->config.u64_keys)
      state->config.build_flags |= VK_BUILD_FLAG_64BIT_KEYS;
   if (state->config.late_pair_compression)
      state->config.build_flags |= VK_BUILD_FLAG_HAS_QUADS;
   if (state->config.internal_type == VK_INTERNAL_BUILD_TYPE_TOPDOWN)
      state->config.build_flags |= VK_BUILD_FLAG_TOPDOWN;

   uint32_t keyval_size = state->config.u64_keys ? sizeof(struct key64_id_pair) : sizeof(struct key32_id_pair);
   uint32_t morton_keyvals_per_workgroup = args->morton_sort_workgroup_size * args->morton_sort_kvs_per_thread;
   state->morton_sort_dispatch_size = DIV_ROUND_UP(leaf_count, morton_keyvals_per_workgroup);
   state->morton_sort_passes = util_logbase2_ceil(state->morton_sort_dispatch_size) + 1;
   uint32_t morton_sort_internal_size = state->morton_sort_passes * sizeof(struct morton_ready_count);

   uint32_t ir_leaf_size = vk_ir_node_size(vk_get_as_geometry_type(build_info), state->config.build_flags);

   uint32_t offset = 0;

   uint32_t ploc_scratch_space = 0;
   uint32_t hploc_scratch_space = 0;
   uint32_t lbvh_node_space = 0;
   uint32_t late_pair_compression_scratch_space = 0;

   if (state->config.internal_type == VK_INTERNAL_BUILD_TYPE_PLOC)
      ploc_scratch_space = DIV_ROUND_UP(leaf_count, PLOC_WORKGROUP_SIZE) * sizeof(struct vk_prefix_scan_partition);
   else if (state->config.internal_type == VK_INTERNAL_BUILD_TYPE_HPLOC)
      hploc_scratch_space = sizeof(uint32_t) * state->internal_node_count;
   else if (state->config.internal_type != VK_INTERNAL_BUILD_TYPE_TOPDOWN)
      lbvh_node_space = sizeof(struct lbvh_node_info) * state->internal_node_count;

   if (state->config.late_pair_compression) {
      late_pair_compression_scratch_space =
         DIV_ROUND_UP(leaf_count, PAIR_TRIANGLES_WORKGROUP_SIZE) * sizeof(struct vk_prefix_scan_partition);
   }

   uint32_t encode_scratch_size = 0;
   if (device->as_build_ops->get_encode_scratch_size)
      encode_scratch_size = device->as_build_ops->get_encode_scratch_size(vk_device_to_handle(device), state);

   state->scratch.header_offset = offset;
   offset += sizeof(struct vk_ir_header);

   /* The encode passes should not need node sorting state. Reuse the space reserved for node sorting. */
   uint32_t encode_scratch_end = offset + encode_scratch_size;

   /* The top-down builder ping-pongs these as td_bref arrays and needs
    * capacity for the triangle-split budget on top of the sortable leaf
    * count. */
   uint32_t keyvals_size =
      MAX2(leaf_count * keyval_size, state->max_leaf_node_count * sizeof(struct td_bref));

   state->scratch.sort_buffer_offset[0] = offset;
   offset += keyvals_size;

   state->scratch.sort_buffer_offset[1] = offset;
   offset += keyvals_size;

   state->scratch.sort_internal_offset = offset;
   /* Internal sorting data is not needed when PLOC/LBVH are invoked,
    * save space by aliasing them.  Top-down builds never morton-sort at
    * all, so they skip the internal sorting space entirely. */
   state->scratch.prefix_sum_partition_offset = offset;
   state->scratch.lbvh_node_offset = offset;
   uint32_t sort_internal_space =
      state->config.internal_type == VK_INTERNAL_BUILD_TYPE_TOPDOWN ? 0 : morton_sort_internal_size;
   offset += MAX4(sort_internal_space, ploc_scratch_space, lbvh_node_space, late_pair_compression_scratch_space);

   state->scratch.hploc_ranges_offset = offset;
   offset += hploc_scratch_space;

   /* Make sure encode scratch space does not overlap the BVH. */
   offset = MAX2(offset, encode_scratch_end);

   state->scratch.ir_offset = offset;
   state->scratch.ir_leaf_size = ir_leaf_size;
   /* max_leaf_node_count leaves room for duplicated split leaves. */
   offset += ir_leaf_size * state->max_leaf_node_count;

   state->scratch.internal_node_offset = offset;
   offset += sizeof(struct vk_ir_box_node) * state->internal_node_count;

   /* Top-down SAH build additional scratch regions */
   if (state->config.internal_type == VK_INTERNAL_BUILD_TYPE_TOPDOWN) {

      /* Task-pool topdown: one task descriptor pool + a parallel per-slot
       * header array (int32, I>0 == active), and a small chunk-scratch
       * pool for multi-chunk reductions. Slots are reused in place
       * (store_task scans the header array for a free slot; completed
       * tasks free theirs), so the pool only holds the live frontier.
       * Trivial (<= 2 leaf) children are resolved inline at spawn time
       * and never stored, so every stored task covers a disjoint range of
       * >= 3 slots of the root range -- at most max_leaf_node_count / 3
       * slots are ever occupied at once, and that many slots always leave
       * a free one for a store.  (The init dispatch stores the root
       * unconditionally, hence the floor of one slot.)  Sized for the
       * budgeted max ref count, since splitting grows the frontier.  Work
       * discovery is a distributed spreading scan of the header array. */
      uint32_t pool_slots = MAX2(state->max_leaf_node_count / 3, 1u);
      state->scratch.td_pool_size = pool_slots;
      state->scratch.td_pool_tasks_offset = offset;
      offset += sizeof(struct td_pool_task) * pool_slots;
      state->scratch.td_pool_header_offset = offset;
      offset += sizeof(int32_t) * pool_slots;
      state->scratch.td_pool_chunk_scratch_offset = offset;
      offset += sizeof(struct td_pool_chunk_scratch) * TD_POOL_SCRATCH_SLOTS;
   }

   state->scratch.size = offset;

   if (build_info->type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR && args->has_update) {
      state->scratch.update_size = device->as_build_ops->get_update_scratch_size(vk_device_to_handle(device), state);
   } else {
      state->scratch.update_size = offset;
   }
}

struct bvh_batch_state {
   bool any_updateable;
   bool any_non_updateable;
   bool any_late_pair_compression;
   bool any_ploc;
   bool any_hploc;
   bool any_lbvh;
   bool any_update;
   bool any_topdown;
};

struct vk_bvh_build_pipeline_layout_key {
   enum vk_meta_object_key_type type;
   uint32_t size;
};

struct vk_bvh_build_pipeline_key {
   enum vk_meta_object_key_type type;
   uint32_t flags;
};

VkResult
vk_get_bvh_build_pipeline_layout(struct vk_device *device, struct vk_meta_device *meta,
                                 unsigned push_constant_size, VkPipelineLayout *layout)
{
   struct vk_bvh_build_pipeline_layout_key key = {
      .type = VK_META_OBJECT_KEY_BVH_PIPELINE_LAYOUT,
      .size = push_constant_size,
   };

   VkPushConstantRange push_constant_range = {
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      .size = push_constant_size,
   };

   return vk_meta_get_pipeline_layout(
      device, meta, NULL, &push_constant_range, &key, sizeof(key), layout);
}

VkResult
vk_get_bvh_build_pipeline_spv(struct vk_device *device, struct vk_meta_device *meta,
                              enum vk_meta_object_key_type type, const uint32_t *spv,
                              uint32_t spv_size, unsigned push_constant_size,
                              const struct vk_acceleration_structure_build_args *args,
                              uint32_t flags, VkPipeline *pipeline,
                              bool unaligned_dispatch)
{
   VkPipelineLayout layout;
   VkResult result = vk_get_bvh_build_pipeline_layout(device, meta, push_constant_size, &layout);
   if (result != VK_SUCCESS)
      return result;

   struct vk_bvh_build_pipeline_key key = {
      .type = type,
      .flags = flags,
   };

   VkPipeline pipeline_from_cache = vk_meta_lookup_pipeline(meta, &key, sizeof(key));
   if (pipeline_from_cache != VK_NULL_HANDLE) {
      *pipeline = pipeline_from_cache;
      return VK_SUCCESS;
   }

   VkShaderModuleCreateInfo module_info = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .pNext = NULL,
      .flags = 0,
      .codeSize = spv_size,
      .pCode = spv,
   };

   VkSpecializationMapEntry spec_map[7] = {
      {
         .constantID = SUBGROUP_SIZE_ID,
         .offset = 0,
         .size = sizeof(args->subgroup_size),
      },
      {
         .constantID = BVH_BOUNDS_OFFSET_ID,
         .offset = sizeof(args->subgroup_size),
         .size = sizeof(args->bvh_bounds_offset),
      },
      {
         .constantID = BUILD_FLAGS_ID,
         .offset = sizeof(args->subgroup_size) + sizeof(args->bvh_bounds_offset),
         .size = sizeof(flags),
      },
      {
         .constantID = ROOT_FLAGS_OFFSET_ID,
         .offset = sizeof(args->subgroup_size) + sizeof(args->bvh_bounds_offset) + sizeof(flags),
         .size = sizeof(args->root_flags_offset),
      },
      {
         .constantID = MORTON_SORT_WORKGROUP_SIZE_ID,
         .offset = sizeof(args->subgroup_size) + sizeof(args->bvh_bounds_offset) +
                   sizeof(flags) + sizeof(args->root_flags_offset),
         .size = sizeof(args->morton_sort_workgroup_size),
      },
      {
         .constantID = MORTON_SORT_KVS_PER_THREAD_ID,
         .offset = sizeof(args->subgroup_size) + sizeof(args->bvh_bounds_offset) +
                   sizeof(flags) + sizeof(args->root_flags_offset) + sizeof(args->morton_sort_workgroup_size),
         .size = sizeof(args->morton_sort_kvs_per_thread),
      },
      {
         .constantID = LEAF_COUNT_OFFSET_ID,
         .offset = sizeof(args->subgroup_size) + sizeof(args->bvh_bounds_offset) +
                   sizeof(flags) + sizeof(args->root_flags_offset) + sizeof(args->morton_sort_workgroup_size) +
                   sizeof(args->morton_sort_kvs_per_thread),
         .size = sizeof(args->leaf_count_offset),
      }
   };

   uint32_t spec_constants[7] = {
      args->subgroup_size,
      args->bvh_bounds_offset,
      flags,
      args->root_flags_offset,
      args->morton_sort_workgroup_size,
      args->morton_sort_kvs_per_thread,
      args->leaf_count_offset,
   };

   VkSpecializationInfo spec_info = {
      .mapEntryCount = ARRAY_SIZE(spec_map),
      .pMapEntries = spec_map,
      .dataSize = sizeof(spec_constants),
      .pData = spec_constants,
   };

   VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT rssci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT,
      .pNext = &module_info,
      .requiredSubgroupSize = args->subgroup_size,
   };

   uint32_t shader_flags = VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT_EXT;

   VkPipelineShaderStageCreateInfo shader_stage = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
      .pNext = &rssci,
      .flags = shader_flags,
      .stage = VK_SHADER_STAGE_COMPUTE_BIT,
      .pName = "main",
      .pSpecializationInfo = &spec_info,
   };

   VkPipelineCreateFlags2CreateInfo pipeline_flags_info = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATE_FLAGS_2_CREATE_INFO,
      .flags = unaligned_dispatch ? VK_PIPELINE_CREATE_2_UNALIGNED_DISPATCH_BIT_MESA : 0,
   };

   VkComputePipelineCreateInfo pipeline_info = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .pNext = &pipeline_flags_info,
      .stage = shader_stage,
      .flags = 0,
      .layout = layout,
   };

   return vk_meta_create_compute_pipeline(device, meta, &pipeline_info,
                                          &key, sizeof(key), pipeline);
}

static uint32_t
pack_geometry_id_and_flags(uint32_t geometry_id, uint32_t flags)
{
   uint32_t geometry_id_and_flags = geometry_id;
   if (flags & VK_GEOMETRY_OPAQUE_BIT_KHR)
      geometry_id_and_flags |= VK_GEOMETRY_OPAQUE;

   return geometry_id_and_flags;
}

struct vk_bvh_geometry_data
vk_fill_geometry_data(VkAccelerationStructureTypeKHR type, uint32_t first_id, uint32_t geom_index,
                      const VkAccelerationStructureGeometryKHR *geometry,
                      const VkAccelerationStructureBuildRangeInfoKHR *build_range_info)
{
   struct vk_bvh_geometry_data data = {
      .first_id = first_id,
      .geometry_id = pack_geometry_id_and_flags(geom_index, geometry->flags),
      .geometry_type = geometry->geometryType,
   };

   switch (geometry->geometryType) {
   case VK_GEOMETRY_TYPE_TRIANGLES_KHR:
      assert(type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR);

      data.data = geometry->geometry.triangles.vertexData.deviceAddress +
                  build_range_info->firstVertex * geometry->geometry.triangles.vertexStride;
      data.indices = geometry->geometry.triangles.indexData.deviceAddress;

      if (geometry->geometry.triangles.indexType == VK_INDEX_TYPE_NONE_KHR)
         data.data += build_range_info->primitiveOffset;
      else
         data.indices += build_range_info->primitiveOffset;

      data.transform = geometry->geometry.triangles.transformData.deviceAddress;
      if (data.transform)
         data.transform += build_range_info->transformOffset;

      data.stride = geometry->geometry.triangles.vertexStride;
      data.vertex_format = geometry->geometry.triangles.vertexFormat;
      data.index_format = geometry->geometry.triangles.indexType;
      break;
   case VK_GEOMETRY_TYPE_AABBS_KHR:
      assert(type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR);

      data.data = geometry->geometry.aabbs.data.deviceAddress + build_range_info->primitiveOffset;
      data.stride = geometry->geometry.aabbs.stride;
      break;
   case VK_GEOMETRY_TYPE_INSTANCES_KHR:
      assert(type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR);

      data.data = geometry->geometry.instances.data.deviceAddress + build_range_info->primitiveOffset;

      if (geometry->geometry.instances.arrayOfPointers)
         data.stride = 8;
      else
         data.stride = sizeof(VkAccelerationStructureInstanceKHR);
      break;
   default:
      UNREACHABLE("Unknown geometryType");
   }

   return data;
}

void
vk_accel_struct_cmd_begin_debug_marker_formatted(VkCommandBuffer commandBuffer, const char *format, ...)
{
   VK_FROM_HANDLE(vk_command_buffer, cmd_buffer, commandBuffer);
   struct vk_device *device = cmd_buffer->base.device;

   va_list ap;
   va_start(ap, format);
   char *name = NULL;
   vasprintf(&name, format, ap);
   va_end(ap);

   if (!name)
      return;

   VkDebugMarkerMarkerInfoEXT marker_info = {
      .sType = VK_STRUCTURE_TYPE_DEBUG_MARKER_MARKER_INFO_EXT,
      .pMarkerName = name,
   };

   device->dispatch_table.CmdDebugMarkerBeginEXT(commandBuffer, &marker_info);

   free(name);
}

void
vk_accel_struct_cmd_begin_debug_marker(VkCommandBuffer commandBuffer,
                                       struct vk_acceleration_structure_build_marker *marker)
{
   char name[256];
   switch (marker->step) {
   case VK_ACCELERATION_STRUCTURE_BUILD_STEP_TOP:
      snprintf(name, sizeof(name), "vkCmdBuildAccelerationStructuresKHR(blas_count=%u, tlas_count=%u)",
               marker->top.blas_count, marker->top.tlas_count);
      break;
   case VK_ACCELERATION_STRUCTURE_BUILD_STEP_BUILD_LEAVES:
      snprintf(name, sizeof(name), "build_leaves");
      break;
   case VK_ACCELERATION_STRUCTURE_BUILD_STEP_MORTON_SORT:
      snprintf(name, sizeof(name), "morton_sort");
      break;
   case VK_ACCELERATION_STRUCTURE_BUILD_STEP_LBVH_MAIN:
      snprintf(name, sizeof(name), "lbvh_main");
      break;
   case VK_ACCELERATION_STRUCTURE_BUILD_STEP_LBVH_GENERATE_IR:
      snprintf(name, sizeof(name), "lbvh_generate_ir");
      break;
   case VK_ACCELERATION_STRUCTURE_BUILD_STEP_PLOC_BUILD_INTERNAL:
      snprintf(name, sizeof(name), "ploc_build_internal");
      break;
   case VK_ACCELERATION_STRUCTURE_BUILD_STEP_HPLOC_BUILD_INTERNAL:
      snprintf(name, sizeof(name), "hploc_build_internal");
      break;
   case VK_ACCELERATION_STRUCTURE_BUILD_STEP_TOPDOWN_BUILD:
      snprintf(name, sizeof(name), "topdown_build");
      break;
   default:
      UNREACHABLE("Invalid build step");
   }

   vk_accel_struct_cmd_begin_debug_marker_formatted(commandBuffer, "%s", name);
}

void
vk_accel_struct_cmd_end_debug_marker(VkCommandBuffer commandBuffer,
                                     struct vk_acceleration_structure_build_marker *marker)
{
   VK_FROM_HANDLE(vk_command_buffer, cmd_buffer, commandBuffer);
   struct vk_device *device = cmd_buffer->base.device;

   device->dispatch_table.CmdDebugMarkerEndEXT(commandBuffer);
}

static VkResult
build_leaves(VkCommandBuffer commandBuffer, struct vk_device *device,
             struct vk_meta_device *meta,
             const struct vk_acceleration_structure_build_args *args,
             struct vk_acceleration_structure_build_state *states,
             uint32_t build_count, uint32_t build_flags)
{
   VkPipeline pipeline;
   VkPipelineLayout layout;

   /* Many apps are broken and will make inactive primitives active when
    * updating, even though this is disallowed by the spec.  To handle this,
    * we use a different variant for updateable acceleration structures when
    * the driver implements an update pass. This passes through inactive leaf
    * nodes as if they were active, with an empty bounding box. It's then the
    * driver or HW's responsibility to filter out inactive nodes.
    */
   const uint32_t *spirv = leaf_spv;
   size_t spirv_size = sizeof(leaf_spv);

   if (device->as_build_ops->leaf_spirv_override) {
      spirv = device->as_build_ops->leaf_spirv_override;
      spirv_size = device->as_build_ops->leaf_spirv_override_size;
   }

   VkResult result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_LEAF,
                                                   spirv, spirv_size, sizeof(struct leaf_args),
                                                   args, build_flags,
                                                   &pipeline,
                                                   true /* unaligned_dispatch */);
   if (result != VK_SUCCESS)
      return result;

   result = vk_get_bvh_build_pipeline_layout(device, meta, sizeof(struct leaf_args), &layout);
   if (result != VK_SUCCESS)
      return result;

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_BUILD_LEAVES,
      };
      device->as_build_ops->begin_debug_marker(commandBuffer, &marker);
   }

   const struct vk_device_dispatch_table *disp = &device->dispatch_table;
   disp->CmdBindPipeline(
      commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

   for (uint32_t i = 0; i < build_count; ++i) {
      if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_UPDATE)
         continue;
      if ((states[i].config.build_flags & VK_LEAF_BUILD_FLAGS) != build_flags)
         continue;

      const VkAccelerationStructureBuildGeometryInfoKHR *build_info = states[i].build_info;

      uint64_t scratch_addr = build_info->scratchData.deviceAddress;
      struct leaf_args leaf_consts = {
         .bvh = scratch_addr + states[i].scratch.ir_offset,
         .header = scratch_addr + states[i].scratch.header_offset,
         .ids = scratch_addr + states[i].scratch.sort_buffer_offset[0],
      };

      for (unsigned j = 0; j < build_info->geometryCount; ++j) {
         const VkAccelerationStructureGeometryKHR *geom =
            build_info->pGeometries ? &build_info->pGeometries[j] : build_info->ppGeometries[j];

         const VkAccelerationStructureBuildRangeInfoKHR *build_range_info = &states[i].build_range_infos[j];

         if (build_range_info->primitiveCount == 0)
            continue;

         leaf_consts.geom_data = vk_fill_geometry_data(build_info->type, states[i].leaf_node_count, j, geom, build_range_info);

         disp->CmdPushConstants(commandBuffer, layout,
                                VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(leaf_consts), &leaf_consts);
         device->cmd_dispatch_unaligned(commandBuffer, build_range_info->primitiveCount, 1, 1);

         states[i].leaf_node_count += build_range_info->primitiveCount;
      }
   }

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_BUILD_LEAVES,
      };
      device->as_build_ops->end_debug_marker(commandBuffer, &marker);
   }

   return VK_SUCCESS;
}

static VkResult
morton_generate(VkCommandBuffer commandBuffer, struct vk_device *device,
                struct vk_meta_device *meta,
                const struct vk_acceleration_structure_build_args *args,
                struct vk_acceleration_structure_build_state *states,
                uint32_t build_count, uint32_t build_flags)
{
   VkPipeline pipeline;
   VkPipelineLayout layout;

   VkResult result;
   if (build_flags & VK_BUILD_FLAG_64BIT_KEYS) {
      result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_MORTON,
                                             morton64_spv, sizeof(morton64_spv),
                                             sizeof(struct morton_sort_args), args,
                                             build_flags, &pipeline,
                                             false /* unaligned_dispatch */);
   } else {
      result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_MORTON,
                                             morton32_spv, sizeof(morton32_spv),
                                             sizeof(struct morton_sort_args), args,
                                             build_flags, &pipeline,
                                             false /* unaligned_dispatch */);
   }

   if (result != VK_SUCCESS)
      return result;

   result = vk_get_bvh_build_pipeline_layout(device, meta, sizeof(struct morton_sort_args), &layout);
   if (result != VK_SUCCESS)
      return result;

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_MORTON_SORT,
      };
      device->as_build_ops->begin_debug_marker(commandBuffer, &marker);
   }

   const struct vk_device_dispatch_table *disp = &device->dispatch_table;
   disp->CmdBindPipeline(
      commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

   for (uint32_t i = 0; i < build_count; ++i) {
      if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_UPDATE)
         continue;
      if ((states[i].config.build_flags & VK_MORTON_BUILD_FLAGS) != build_flags)
         continue;
      if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_TOPDOWN)
         continue;

      uint64_t scratch_addr = states[i].build_info->scratchData.deviceAddress;
      const struct morton_sort_args consts = {
         .bvh = scratch_addr + states[i].scratch.ir_offset,
         .header = scratch_addr + states[i].scratch.header_offset,
         .ids_even = scratch_addr + states[i].scratch.sort_buffer_offset[0],
         .ids_odd = scratch_addr + states[i].scratch.sort_buffer_offset[1],
         .counts = scratch_addr + states[i].scratch.sort_internal_offset,
         .leaf_count = states[i].leaf_node_count,
      };

      disp->CmdPushConstants(commandBuffer, layout,
                             VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(consts), &consts);
      disp->CmdDispatch(commandBuffer, states[i].morton_sort_dispatch_size, 1, 1);

      states[i].scratch_offset = states[i].scratch.sort_buffer_offset[states[i].morton_sort_passes & 0x1];
   }

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_MORTON_SORT,
      };
      device->as_build_ops->end_debug_marker(commandBuffer, &marker);
   }

   return VK_SUCCESS;
}

static VkResult
pair_triangles(VkCommandBuffer commandBuffer, struct vk_device *device,
               struct vk_meta_device *meta,
               const struct vk_acceleration_structure_build_args *args,
               struct vk_acceleration_structure_build_state *states,
               uint32_t build_count, uint32_t build_flags)
{
   VkPipeline pipeline;
   VkPipelineLayout layout;

   const uint32_t *spirv = pair_triangles_spv;
   size_t spirv_size = sizeof(pair_triangles_spv);

   if (device->as_build_ops->pair_triangles_spirv_override) {
      spirv = device->as_build_ops->pair_triangles_spirv_override;
      spirv_size = device->as_build_ops->pair_triangles_spirv_override_size;
   }

   VkResult result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_PAIR_TRIANGLES,
                                                   spirv, spirv_size,
                                                   sizeof(struct pair_triangles_args), args, build_flags,
                                                   &pipeline,
                                                   false /* unaligned_dispatch */);
   if (result != VK_SUCCESS)
      return result;

   result = vk_get_bvh_build_pipeline_layout(device, meta, sizeof(struct pair_triangles_args), &layout);
   if (result != VK_SUCCESS)
      return result;

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_PAIR_TRIANGLES,
      };
      device->as_build_ops->begin_debug_marker(commandBuffer, &marker);
   }

   const struct vk_device_dispatch_table *disp = &device->dispatch_table;
   disp->CmdBindPipeline(
      commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

   for (uint32_t i = 0; i < build_count; i++) {
      if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_UPDATE)
         continue;
      if ((states[i].config.build_flags & VK_PAIR_TRIANGLES_BUILD_FLAGS) != build_flags)
         continue;
      if (!states[i].config.late_pair_compression)
         continue;

      uint32_t src_scratch_offset = states[i].scratch_offset;

      uint64_t scratch_addr = states[i].build_info->scratchData.deviceAddress;
      const struct pair_triangles_args consts = {
         .bvh = scratch_addr + states[i].scratch.ir_offset,
         .header = scratch_addr + states[i].scratch.header_offset,
         .src_ids = scratch_addr + src_scratch_offset,
         .prefix_scan_partitions = scratch_addr + states[i].scratch.prefix_sum_partition_offset,
      };

      disp->CmdPushConstants(commandBuffer, layout,
                             VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(consts), &consts);
      disp->CmdDispatch(commandBuffer, DIV_ROUND_UP(states[i].leaf_node_count, PAIR_TRIANGLES_WORKGROUP_SIZE), 1, 1);
   }

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_PAIR_TRIANGLES,
      };
      device->as_build_ops->end_debug_marker(commandBuffer, &marker);
   }

   return VK_SUCCESS;
}

static VkResult
id_prefix_sum(VkCommandBuffer commandBuffer, struct vk_device *device,
              struct vk_meta_device *meta,
              const struct vk_acceleration_structure_build_args *args,
              struct vk_acceleration_structure_build_state *states,
              uint32_t build_count, uint32_t build_flags)
{
   VkPipeline pipeline;
   VkPipelineLayout layout;

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_ID_PREFIX_SUM,
      };
      device->as_build_ops->begin_debug_marker(commandBuffer, &marker);
   }

   VkResult result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_ID_PREFIX_SCAN,
                                                   id_prefix_sum_spv, sizeof(id_prefix_sum_spv),
                                                   sizeof(struct id_prefix_sum_args), args, build_flags,
                                                   &pipeline, false /* unaligned_dispatch */);
   if (result != VK_SUCCESS)
      return result;

   result = vk_get_bvh_build_pipeline_layout(device, meta, sizeof(struct id_prefix_sum_args), &layout);
   if (result != VK_SUCCESS)
      return result;

   const struct vk_device_dispatch_table *disp = &device->dispatch_table;
   disp->CmdBindPipeline(
      commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

   for (uint32_t i = 0; i < build_count; i++) {
      if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_UPDATE)
         continue;
      if ((states[i].config.build_flags & VK_ID_PREFIX_SUM_BUILD_FLAGS) != build_flags)
         continue;
      if (!states[i].config.late_pair_compression)
         continue;

      uint64_t scratch_addr = states[i].build_info->scratchData.deviceAddress;
      uint32_t src_scratch_offset = states[i].scratch_offset;
      uint32_t dst_scratch_offset = states[i].scratch_offset == states[i].scratch.sort_buffer_offset[0] ?
                                    states[i].scratch.sort_buffer_offset[1] : states[i].scratch.sort_buffer_offset[0];
      states[i].scratch_offset = dst_scratch_offset;

      const struct id_prefix_sum_args consts = {
         .header = scratch_addr + states[i].scratch.header_offset,
         .src_ids = scratch_addr + src_scratch_offset,
         .dst_ids = scratch_addr + dst_scratch_offset,
         .prefix_scan_partitions = scratch_addr + states[i].scratch.prefix_sum_partition_offset,
      };

      disp->CmdPushConstants(commandBuffer, layout,
                             VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(consts), &consts);
      disp->CmdDispatch(commandBuffer, DIV_ROUND_UP(states[i].leaf_node_count, PAIR_TRIANGLES_WORKGROUP_SIZE), 1, 1);
   }

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_ID_PREFIX_SUM,
      };
      device->as_build_ops->end_debug_marker(commandBuffer, &marker);
   }

   return VK_SUCCESS;
}

static VkResult
lbvh_main(VkCommandBuffer commandBuffer, struct vk_device *device,
                    struct vk_meta_device *meta,
                    const struct vk_acceleration_structure_build_args *args,
                    struct vk_acceleration_structure_build_state *states,
                    uint32_t build_count, uint32_t build_flags)
{
   VkPipeline pipeline;
   VkPipelineLayout layout;

   VkResult result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_LBVH_MAIN,
                                                   lbvh_main_spv, sizeof(lbvh_main_spv),
                                                   sizeof(struct lbvh_main_args), args, build_flags,
                                                   &pipeline,
                                                   true /* unaligned_dispatch */);
   if (result != VK_SUCCESS)
      return result;

   result = vk_get_bvh_build_pipeline_layout(device, meta, sizeof(struct lbvh_main_args), &layout);
   if (result != VK_SUCCESS)
      return result;

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_LBVH_MAIN,
      };
      device->as_build_ops->begin_debug_marker(commandBuffer, &marker);
   }

   const struct vk_device_dispatch_table *disp = &device->dispatch_table;
   disp->CmdBindPipeline(
      commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

   for (uint32_t i = 0; i < build_count; ++i) {
      if (states[i].config.internal_type != VK_INTERNAL_BUILD_TYPE_LBVH)
         continue;
      if ((states[i].config.build_flags & VK_LBVH_MAIN_BUILD_FLAGS) != build_flags)
         continue;

      uint32_t src_scratch_offset = states[i].scratch_offset;

      uint64_t scratch_addr = states[i].build_info->scratchData.deviceAddress;
      const struct lbvh_main_args consts = {
         .bvh = scratch_addr + states[i].scratch.ir_offset,
         .src_ids = scratch_addr + src_scratch_offset,
         .node_info = scratch_addr + states[i].scratch.lbvh_node_offset,
         .header = scratch_addr + states[i].scratch.header_offset,
         .internal_node_base = states[i].scratch.internal_node_offset - states[i].scratch.ir_offset,
      };

      disp->CmdPushConstants(commandBuffer, layout,
                             VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(consts), &consts);
      device->cmd_dispatch_unaligned(commandBuffer, states[i].internal_node_count, 1, 1);
   }

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_LBVH_MAIN,
      };
      device->as_build_ops->end_debug_marker(commandBuffer, &marker);
   }

   return VK_SUCCESS;
}

static VkResult
lbvh_generate_ir(VkCommandBuffer commandBuffer, struct vk_device *device,
                 struct vk_meta_device *meta,
                 const struct vk_acceleration_structure_build_args *args,
                 struct vk_acceleration_structure_build_state *states,
                 uint32_t build_count, uint32_t build_flags)
{
   VkPipeline pipeline;
   VkPipelineLayout layout;

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_LBVH_GENERATE_IR,
      };
      device->as_build_ops->begin_debug_marker(commandBuffer, &marker);
   }

   VkResult result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_LBVH_GENERATE_IR,
                                                   lbvh_generate_ir_spv, sizeof(lbvh_generate_ir_spv),
                                                   sizeof(struct lbvh_generate_ir_args), args, build_flags,
                                                   &pipeline, true /* unaligned_dispatch */);
   if (result != VK_SUCCESS)
      return result;

   result = vk_get_bvh_build_pipeline_layout(device, meta, sizeof(struct lbvh_generate_ir_args), &layout);
   if (result != VK_SUCCESS)
      return result;

   const struct vk_device_dispatch_table *disp = &device->dispatch_table;
   disp->CmdBindPipeline(
      commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

   for (uint32_t i = 0; i < build_count; ++i) {
      if (states[i].config.internal_type != VK_INTERNAL_BUILD_TYPE_LBVH)
         continue;
      if ((states[i].config.build_flags & VK_LBVH_GENERATE_IR_BUILD_FLAGS) != build_flags)
         continue;

      uint64_t scratch_addr = states[i].build_info->scratchData.deviceAddress;
      const struct lbvh_generate_ir_args consts = {
         .bvh = scratch_addr + states[i].scratch.ir_offset,
         .node_info = scratch_addr + states[i].scratch.lbvh_node_offset,
         .header = scratch_addr + states[i].scratch.header_offset,
         .internal_node_base = states[i].scratch.internal_node_offset - states[i].scratch.ir_offset,
      };

      disp->CmdPushConstants(commandBuffer, layout,
                             VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(consts), &consts);
      device->cmd_dispatch_unaligned(commandBuffer, states[i].internal_node_count, 1, 1);
   }

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_LBVH_GENERATE_IR,
      };
      device->as_build_ops->end_debug_marker(commandBuffer, &marker);
   }

   return VK_SUCCESS;
}

static VkResult
ploc_build_internal(VkCommandBuffer commandBuffer, struct vk_device *device,
                    struct vk_meta_device *meta,
                    const struct vk_acceleration_structure_build_args *args,
                    struct vk_acceleration_structure_build_state *states,
                    uint32_t build_count, uint32_t build_flags)
{
   VkPipeline pipeline;
   VkPipelineLayout layout;

   VkResult result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_PLOC, ploc_spv,
                                                   sizeof(ploc_spv), sizeof(struct ploc_args),
                                                   args, build_flags, &pipeline,
                                                   false /* unaligned_dispatch */);
   if (result != VK_SUCCESS)
      return result;

   result = vk_get_bvh_build_pipeline_layout(device, meta, sizeof(struct ploc_args), &layout);
   if (result != VK_SUCCESS)
      return result;

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_PLOC_BUILD_INTERNAL,
      };
      device->as_build_ops->begin_debug_marker(commandBuffer, &marker);
   }

   const struct vk_device_dispatch_table *disp = &device->dispatch_table;
   disp->CmdBindPipeline(
      commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

   for (uint32_t i = 0; i < build_count; ++i) {
      if (states[i].config.internal_type != VK_INTERNAL_BUILD_TYPE_PLOC)
         continue;
      if ((states[i].config.build_flags & VK_PLOC_BUILD_FLAGS) != build_flags)
         continue;

      uint32_t src_scratch_offset = states[i].scratch_offset;
      uint32_t dst_scratch_offset = (src_scratch_offset == states[i].scratch.sort_buffer_offset[0])
                                       ? states[i].scratch.sort_buffer_offset[1]
                                       : states[i].scratch.sort_buffer_offset[0];

      uint64_t scratch_addr = states[i].build_info->scratchData.deviceAddress;
      const struct ploc_args consts = {
         .bvh = scratch_addr + states[i].scratch.ir_offset,
         .header = scratch_addr + states[i].scratch.header_offset,
         .ids_0 = scratch_addr + src_scratch_offset,
         .ids_1 = scratch_addr + dst_scratch_offset,
         .prefix_scan_partitions = scratch_addr + states[i].scratch.prefix_sum_partition_offset,
         .internal_node_offset = states[i].scratch.internal_node_offset - states[i].scratch.ir_offset,
      };

      disp->CmdPushConstants(commandBuffer, layout,
                             VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(consts), &consts);
      disp->CmdDispatch(commandBuffer, MAX2(DIV_ROUND_UP(states[i].leaf_node_count, PLOC_WORKGROUP_SIZE), 1), 1, 1);
   }

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_PLOC_BUILD_INTERNAL,
      };
      device->as_build_ops->end_debug_marker(commandBuffer, &marker);
   }

   return VK_SUCCESS;
}

static VkResult
hploc_build_internal(VkCommandBuffer commandBuffer, struct vk_device *device,
                     struct vk_meta_device *meta,
                     const struct vk_acceleration_structure_build_args *args,
                     struct vk_acceleration_structure_build_state *states,
                     uint32_t build_count, uint32_t build_flags)
{
   VkPipeline pipeline;
   VkPipelineLayout layout;

   VkResult result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_HPLOC, hploc_spv,
                                                   sizeof(hploc_spv), sizeof(struct hploc_args),
                                                   args, build_flags, &pipeline,
                                                   false /* unaligned_dispatch */);
   if (result != VK_SUCCESS)
      return result;

   result = vk_get_bvh_build_pipeline_layout(device, meta, sizeof(struct hploc_args), &layout);
   if (result != VK_SUCCESS)
      return result;

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_HPLOC_BUILD_INTERNAL,
      };
      device->as_build_ops->begin_debug_marker(commandBuffer, &marker);
   }

   const struct vk_device_dispatch_table *disp = &device->dispatch_table;
   disp->CmdBindPipeline(
      commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

   for (uint32_t i = 0; i < build_count; ++i) {
      if (states[i].config.internal_type != VK_INTERNAL_BUILD_TYPE_HPLOC)
         continue;
      if ((states[i].config.build_flags & VK_HPLOC_BUILD_FLAGS) != build_flags)
         continue;

      assert(args->subgroup_size <= 64);

      uint64_t scratch_addr = states[i].build_info->scratchData.deviceAddress;
      const struct hploc_args consts = {
         .header = scratch_addr + states[i].scratch.header_offset,
         .bvh = scratch_addr + states[i].scratch.ir_offset,
         .ranges = scratch_addr + states[i].scratch.hploc_ranges_offset,
         .ids = scratch_addr + states[i].scratch_offset,
         .internal_node_base = states[i].scratch.internal_node_offset - states[i].scratch.ir_offset,
      };

      disp->CmdPushConstants(commandBuffer, layout,
                             VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(consts), &consts);
      disp->CmdDispatch(commandBuffer, MAX2(DIV_ROUND_UP(states[i].leaf_node_count, args->subgroup_size), 1), 1, 1);
   }

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_HPLOC_BUILD_INTERNAL,
      };
      device->as_build_ops->end_debug_marker(commandBuffer, &marker);
   }

   return VK_SUCCESS;
}

VkResult
vk_build_stage(vk_build_stage_cb cb, VkCommandBuffer commandBuffer, struct vk_device *device,
               struct vk_meta_device *meta, const struct vk_acceleration_structure_build_args *args,
               struct vk_acceleration_structure_build_state *states, uint32_t build_count,
               uint32_t build_flags_mask, bool update)
{
   for (uint32_t i = 0; i < build_count; i++) {
      bool build_is_update = states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_UPDATE;
      if (states[i].processed || (update != build_is_update)) {
         states[i].processed = false;
         continue;
      }

      uint32_t build_flags = states[i].config.build_flags & build_flags_mask;

      VkResult result = cb(commandBuffer, device, meta, args, states, build_count, build_flags);
      if (result != VK_SUCCESS)
         return result;

      for (uint32_t j = i + 1; j < build_count; j++) {
         if ((states[j].config.build_flags & build_flags_mask) == build_flags)
            states[j].processed = true;
      }
   }

   return VK_SUCCESS;
}

/* Task-pool top-down SAH builder (Vinkler 2013).
 * Two dispatches per build:
 *   1) Init (init_mode=1): clears the pool header array and seeds the
 *      root task at slot 0.
 *   2) Main (init_mode=0): persistent-warps build loop.  Each WG is
 *      one subgroup; WGs fetch ACTIVE slots from the pool, process the
 *      task end-to-end, spawn 0-2 children back into the pool, and
 *      loop until the global active counter reaches zero.
 */
static VkResult
topdown_taskpool_build_internal(VkCommandBuffer commandBuffer,
                                struct vk_device *device, struct vk_meta_device *meta,
                                const struct vk_acceleration_structure_build_args *args,
                                struct vk_acceleration_structure_build_state *states,
                                uint32_t build_count)
{
   VkPipelineLayout layout;

   uint32_t base_flags = 0;
   if (args->propagate_cull_flags)
      base_flags |= VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS;

   VkResult result = vk_get_bvh_build_pipeline_layout(device, meta, sizeof(struct topdown_pool_args), &layout);
   if (result != VK_SUCCESS)
      return result;

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_TOPDOWN_BUILD,
      };
      device->as_build_ops->begin_debug_marker(commandBuffer, &marker);
   }

   const struct vk_device_dispatch_table *disp = &device->dispatch_table;

   const uint32_t persistent_wg_count = args->topdown_persistent_wg_count ?
      args->topdown_persistent_wg_count : TD_POOL_PERSISTENT_WG_COUNT_DEFAULT;

   for (uint32_t i = 0; i < build_count; ++i) {
      if (states[i].config.internal_type != VK_INTERNAL_BUILD_TYPE_TOPDOWN)
         continue;

      uint64_t scratch_addr = states[i].build_info->scratchData.deviceAddress;
      uint64_t header_addr = scratch_addr + states[i].scratch.header_offset;
      uint32_t original_leaf_count = states[i].leaf_node_count;

      /* Splitting machinery (enter/exit counters, the eval phase, the
       * partition split path) is a pipeline variant: builds that can
       * grant splits (budget > 0) use it; everything else gets codegen
       * untouched by the splitting code. */
      uint32_t flags = base_flags;
      if (states[i].split_leaf_budget > 0)
         flags |= VK_BUILD_FLAG_TOPDOWN_SPLITS;

      VkPipeline pipeline;
      result = vk_get_bvh_build_pipeline_spv(device, meta, VK_META_OBJECT_KEY_TOPDOWN_TASKPOOL,
                                             topdown_taskpool_spv, sizeof(topdown_taskpool_spv),
                                             sizeof(struct topdown_pool_args),
                                             args, flags, &pipeline,
                                             false /* unaligned_dispatch */);
      if (result != VK_SUCCESS)
         return result;

      disp->CmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);

      struct topdown_pool_args consts = {
         .header = header_addr,
         .bvh = scratch_addr + states[i].scratch.ir_offset,
         .sort_buffer_0 = scratch_addr + states[i].scratch.sort_buffer_offset[0],
         .sort_buffer_1 = scratch_addr + states[i].scratch.sort_buffer_offset[1],
         .pool_tasks = scratch_addr + states[i].scratch.td_pool_tasks_offset,
         .pool_header = scratch_addr + states[i].scratch.td_pool_header_offset,
         .pool_chunk_scratch = scratch_addr + states[i].scratch.td_pool_chunk_scratch_offset,
         .internal_node_offset = states[i].scratch.internal_node_offset - states[i].scratch.ir_offset,
         .ir_leaf_size = states[i].scratch.ir_leaf_size,
         .original_leaf_count = original_leaf_count,
         .max_leaf_count = states[i].max_leaf_node_count,
         .pool_size = states[i].scratch.td_pool_size,
         .init_mode = 1,
         .persistent_wg_count = persistent_wg_count,
         .split_alpha = args->topdown_split_alpha,
      };

      /* Init dispatch: mark every pool slot free (TD_POOL_EMPTY) so
       * store_task's scan-for-empty can claim any of them, then thread 0
       * seeds the root task at slot 0 and publishes its header.  Sized
       * to cover the whole pool with one strided sweep; subgroup-size
       * WG × ceil(pool_size / subgroup) WGs. */
      uint32_t pool_size = states[i].scratch.td_pool_size;
      uint32_t init_wg_count = MAX2(1u, DIV_ROUND_UP(pool_size, args->subgroup_size));
      disp->CmdPushConstants(commandBuffer, layout,
                             VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(consts), &consts);
      disp->CmdDispatch(commandBuffer, init_wg_count, 1, 1);

      vk_bvh_build_barrier_compute_to_compute(commandBuffer, false);

      /* Main dispatch: persistent workers. */
      consts.init_mode = 0;
      disp->CmdPushConstants(commandBuffer, layout,
                             VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(consts), &consts);
      disp->CmdDispatch(commandBuffer, persistent_wg_count, 1, 1);
   }

   if (args->emit_markers) {
      struct vk_acceleration_structure_build_marker marker = {
         .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_TOPDOWN_BUILD,
      };
      device->as_build_ops->end_debug_marker(commandBuffer, &marker);
   }
   return VK_SUCCESS;
}

void
vk_cmd_build_acceleration_structures(VkCommandBuffer commandBuffer,
                                     struct vk_device *device,
                                     struct vk_meta_device *meta,
                                     uint32_t infoCount,
                                     const VkAccelerationStructureBuildGeometryInfoKHR *pInfos,
                                     const VkAccelerationStructureBuildRangeInfoKHR *const *ppBuildRangeInfos,
                                     const struct vk_acceleration_structure_build_args *args)
{
   VK_FROM_HANDLE(vk_command_buffer, cmd_buffer, commandBuffer);
   const struct vk_acceleration_structure_build_ops *ops = device->as_build_ops;

   struct bvh_batch_state batch_state = {0};

   struct vk_acceleration_structure_build_state *states = calloc(infoCount, sizeof(struct vk_acceleration_structure_build_state));

   struct vk_acceleration_structure_build_marker top_marker = {
      .step = VK_ACCELERATION_STRUCTURE_BUILD_STEP_TOP,
   };
   if (args->emit_markers) {
      for (uint32_t i = 0; i < infoCount; ++i) {
         switch (pInfos[i].type) {
         case VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR:
            top_marker.top.tlas_count++;
            break;
         case VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR:
            top_marker.top.blas_count++;
            break;
         default:
            break;
         }
      }
      ops->begin_debug_marker(commandBuffer, &top_marker);
   }

   for (uint32_t i = 0; i < infoCount; ++i) {
      uint32_t leaf_node_count = 0;
      for (uint32_t j = 0; j < pInfos[i].geometryCount; ++j) {
         leaf_node_count += ppBuildRangeInfos[i][j].primitiveCount;
      }

      vk_acceleration_structure_build_state_init(&states[i], cmd_buffer->base.device, leaf_node_count,
                                                 pInfos + i, args);

      states[i].build_range_infos = ppBuildRangeInfos[i];
      /* The leaf node dispatch code uses leaf_node_count as a base index. */
      states[i].leaf_node_count = 0;

      if (states[i].config.updateable)
         batch_state.any_updateable = true;
      else
         batch_state.any_non_updateable = true;

      batch_state.any_late_pair_compression |= states[i].config.late_pair_compression;

      if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_PLOC) {
         batch_state.any_ploc = true;
      } else if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_HPLOC) {
         batch_state.any_hploc = true;
      } else if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_LBVH) {
         batch_state.any_lbvh = true;
      } else if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_TOPDOWN) {
         batch_state.any_topdown = true;
      } else if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_UPDATE) {
         batch_state.any_update = true;
         /* For updates, the leaf node pass never runs, so set leaf_node_count here. */
         states[i].leaf_node_count = leaf_node_count;
      } else {
         UNREACHABLE("Unknown internal_build_type");
      }

      if (states[i].config.internal_type != VK_INTERNAL_BUILD_TYPE_UPDATE) {
         /* The internal node count is updated in lbvh_build_internal for LBVH
          * and from the PLOC shader for PLOC. */
         struct vk_ir_header header = {
            .min_bounds = {0x7fffffff, 0x7fffffff, 0x7fffffff},
            .max_bounds = {0x80000000, 0x80000000, 0x80000000},
            /* Triangle-split allowance (0 = splitting disabled). */
            .td_split_budget = (int32_t)states[i].split_leaf_budget,
            /* Identity for the task-pool topdown root scene bounds
             * (emulated-float INF/-INF); flags AND-identity = all bits so the
             * inverted cull mask in the upper bits survives propagation. */
            .td_root_seg_min = {0x7fffffff, 0x7fffffff, 0x7fffffff},
            .td_root_seg_max = {0x80000000, 0x80000000, 0x80000000},
            .td_root_centroid_min = {0x7fffffff, 0x7fffffff, 0x7fffffff},
            .td_root_centroid_max = {0x80000000, 0x80000000, 0x80000000},
            .td_root_flags_and = 0xffffffff,
            .dispatch_size_y = 1,
            .dispatch_size_z = 1,
            .sync_data =
               {
                  .current_phase_end_counter = TASK_INDEX_INVALID,
                  /* Will be updated by the first PLOC shader invocation */
                  .task_counts = {TASK_INDEX_INVALID, TASK_INDEX_INVALID},
               },
         };

         device->write_buffer_cp(commandBuffer, pInfos[i].scratchData.deviceAddress + states[i].scratch.header_offset,
                                 &header, sizeof(header));
      }
   }

   if (batch_state.any_update)
      ops->init_update_scratch(commandBuffer, states, infoCount);

   bool flushed_compute_after_init_update_scratch = false;

   /* Wait for the write_buffer_cp to land before using in compute shaders */
   device->flush_buffer_write_cp(commandBuffer);
   device->dispatch_table.CmdPipelineBarrier(commandBuffer,
                                             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                             0, /* dependencyFlags */
                                             1,
                                             &(VkMemoryBarrier) {
                                                .srcAccessMask = 0,
                                                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                                             }, 0, NULL, 0, NULL);

   if (batch_state.any_lbvh || batch_state.any_ploc || batch_state.any_hploc ||
       batch_state.any_topdown) {
      VkResult result = vk_build_stage(build_leaves, commandBuffer, device, meta, args, states, infoCount,
                                       VK_LEAF_BUILD_FLAGS, false);
      if (result != VK_SUCCESS) {
         free(states);
         vk_command_buffer_set_error(cmd_buffer, result);
         return;
      }

      vk_bvh_build_barrier_compute_to_compute(commandBuffer, false);

      if (batch_state.any_topdown) {
         result = topdown_taskpool_build_internal(commandBuffer, device, meta, args,
                                                  states, infoCount);
         if (result != VK_SUCCESS) {
            free(states);
            vk_command_buffer_set_error(cmd_buffer, result);
            return;
         }
      }

      if (batch_state.any_lbvh || batch_state.any_ploc || batch_state.any_hploc) {
         for (uint32_t i = 0; i < infoCount; ++i) {
            if (states[i].config.internal_type != VK_INTERNAL_BUILD_TYPE_UPDATE &&
                states[i].config.internal_type != VK_INTERNAL_BUILD_TYPE_TOPDOWN) {
               device->cmd_fill_buffer_addr(commandBuffer, pInfos[i].scratchData.deviceAddress + states[i].scratch.sort_internal_offset,
                                            sizeof(struct morton_ready_count) * states[i].morton_sort_passes, 0x0);
            }

            if (states[i].config.internal_type == VK_INTERNAL_BUILD_TYPE_HPLOC) {
               device->cmd_fill_buffer_addr(commandBuffer, pInfos[i].scratchData.deviceAddress + states[i].scratch.hploc_ranges_offset,
                                            sizeof(uint32_t) * states[i].internal_node_count, 0xffffffff);
            }
         }

         vk_bvh_build_barrier_transfer_to_compute(commandBuffer);
         vk_bvh_build_barrier_compute_to_compute(commandBuffer, false);

         result = vk_build_stage(morton_generate, commandBuffer, device, meta, args, states, infoCount, VK_MORTON_BUILD_FLAGS, false);
         if (result != VK_SUCCESS) {
            free(states);
            vk_command_buffer_set_error(cmd_buffer, result);
            return;
         }

         vk_bvh_build_barrier_compute_to_compute(commandBuffer, false);

         if (batch_state.any_late_pair_compression) {
            vk_build_stage(pair_triangles, commandBuffer, device, meta, args, states, infoCount, VK_PAIR_TRIANGLES_BUILD_FLAGS, false);
            vk_bvh_build_barrier_compute_to_compute(commandBuffer, false);
            vk_build_stage(id_prefix_sum, commandBuffer, device, meta, args, states, infoCount, VK_ID_PREFIX_SUM_BUILD_FLAGS, false);
            vk_bvh_build_barrier_compute_to_compute(commandBuffer, false);
         }

         if (batch_state.any_lbvh) {
            result = vk_build_stage(lbvh_main, commandBuffer, device, meta, args, states, infoCount,
                                    VK_LBVH_MAIN_BUILD_FLAGS, false);
            if (result != VK_SUCCESS) {
               free(states);
               vk_command_buffer_set_error(cmd_buffer, result);
               return;
            }

            vk_bvh_build_barrier_compute_to_compute(commandBuffer, false);

            result = vk_build_stage(lbvh_generate_ir, commandBuffer, device, meta, args, states, infoCount,
                                    VK_LBVH_GENERATE_IR_BUILD_FLAGS, false);
            if (result != VK_SUCCESS) {
               free(states);
               vk_command_buffer_set_error(cmd_buffer, result);
               return;
            }
         }

         if (batch_state.any_ploc) {
            result = vk_build_stage(ploc_build_internal, commandBuffer, device, meta, args, states, infoCount,
                                    VK_PLOC_BUILD_FLAGS, false);
            if (result != VK_SUCCESS) {
               vk_command_buffer_set_error(cmd_buffer, result);
               return;
            }
         }

         if (batch_state.any_hploc) {
            result = vk_build_stage(hploc_build_internal, commandBuffer, device, meta, args, states, infoCount,
                                    VK_HPLOC_BUILD_FLAGS, false);
            if (result != VK_SUCCESS) {
               vk_command_buffer_set_error(cmd_buffer, result);
               return;
            }
         }
      }

      flushed_compute_after_init_update_scratch = true;
   }

   ops->encode(commandBuffer, device, meta, args, states, infoCount,
               flushed_compute_after_init_update_scratch);

   if (args->emit_markers)
      device->as_build_ops->end_debug_marker(commandBuffer, &top_marker);

   free(states);
}

void
vk_get_as_build_sizes(VkDevice _device, VkAccelerationStructureBuildTypeKHR buildType,
                      const VkAccelerationStructureBuildGeometryInfoKHR *pBuildInfo,
                      const uint32_t *pMaxPrimitiveCounts,
                      VkAccelerationStructureBuildSizesInfoKHR *pSizeInfo,
                      const struct vk_acceleration_structure_build_args *args)
{
   VK_FROM_HANDLE(vk_device, device, _device);

   uint32_t leaf_count = 0;
   for (uint32_t i = 0; i < pBuildInfo->geometryCount; i++)
      leaf_count += pMaxPrimitiveCounts[i];

   struct vk_acceleration_structure_build_state state = { 0 };
   vk_acceleration_structure_build_state_init(&state, device, leaf_count, pBuildInfo, args);

   pSizeInfo->accelerationStructureSize = device->as_build_ops->get_as_size(_device, &state);
   pSizeInfo->updateScratchSize = state.scratch.update_size;
   pSizeInfo->buildScratchSize = state.scratch.size;
}

/* Return true if the common framework supports using this format for loading
 * vertices. Must match the formats handled by load_vertices() on the GPU.
 */
bool
vk_acceleration_struct_vtx_format_supported(VkFormat format)
{
   switch (format) {
   case VK_FORMAT_R32G32_SFLOAT:
   case VK_FORMAT_R32G32B32_SFLOAT:
   case VK_FORMAT_R32G32B32A32_SFLOAT:
   case VK_FORMAT_R16G16_SFLOAT:
   case VK_FORMAT_R16G16B16_SFLOAT:
   case VK_FORMAT_R16G16B16A16_SFLOAT:
   case VK_FORMAT_R16G16_SNORM:
   case VK_FORMAT_R16G16_UNORM:
   case VK_FORMAT_R16G16B16A16_SNORM:
   case VK_FORMAT_R16G16B16A16_UNORM:
   case VK_FORMAT_R8G8_SNORM:
   case VK_FORMAT_R8G8_UNORM:
   case VK_FORMAT_R8G8B8A8_SNORM:
   case VK_FORMAT_R8G8B8A8_UNORM:
   case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
      return true;
   default:
      return false;
   }
}

/* Stubs of optional functions for drivers that don't implment them. */

VKAPI_ATTR void VKAPI_CALL
vk_common_CmdBuildAccelerationStructuresIndirectKHR(VkCommandBuffer commandBuffer,
                                                    uint32_t infoCount,
                                                    const VkAccelerationStructureBuildGeometryInfoKHR *pInfos,
                                                    const VkDeviceAddress *pIndirectDeviceAddresses,
                                                    const uint32_t *pIndirectStrides,
                                                    const uint32_t *const *ppMaxPrimitiveCounts)
{
   UNREACHABLE("Unimplemented");
}

VKAPI_ATTR VkResult VKAPI_CALL
vk_common_WriteAccelerationStructuresPropertiesKHR(VkDevice _device, uint32_t accelerationStructureCount,
                                                   const VkAccelerationStructureKHR *pAccelerationStructures,
                                                   VkQueryType queryType,
                                                   size_t dataSize,
                                                   void *pData,
                                                   size_t stride)
{
   VK_FROM_HANDLE(vk_device, device, _device);
   UNREACHABLE("Unimplemented");
   return vk_error(device, VK_ERROR_FEATURE_NOT_PRESENT);
}

VKAPI_ATTR VkResult VKAPI_CALL
vk_common_BuildAccelerationStructuresKHR(VkDevice _device,
                                         VkDeferredOperationKHR deferredOperation,
                                         uint32_t infoCount,
                                         const VkAccelerationStructureBuildGeometryInfoKHR *pInfos,
                                         const VkAccelerationStructureBuildRangeInfoKHR *const *ppBuildRangeInfos)
{
   VK_FROM_HANDLE(vk_device, device, _device);
   UNREACHABLE("Unimplemented");
   return vk_error(device, VK_ERROR_FEATURE_NOT_PRESENT);
}

VKAPI_ATTR VkResult VKAPI_CALL
vk_common_CopyAccelerationStructureKHR(VkDevice _device,
                                       VkDeferredOperationKHR deferredOperation,
                                       const VkCopyAccelerationStructureInfoKHR *pInfo)
{
   VK_FROM_HANDLE(vk_device, device, _device);
   UNREACHABLE("Unimplemented");
   return vk_error(device, VK_ERROR_FEATURE_NOT_PRESENT);
}

VKAPI_ATTR VkResult VKAPI_CALL
vk_common_CopyMemoryToAccelerationStructureKHR(VkDevice _device,
                                               VkDeferredOperationKHR deferredOperation,
                                               const VkCopyMemoryToAccelerationStructureInfoKHR *pInfo)
{
   VK_FROM_HANDLE(vk_device, device, _device);
   UNREACHABLE("Unimplemented");
   return vk_error(device, VK_ERROR_FEATURE_NOT_PRESENT);
}

VKAPI_ATTR VkResult VKAPI_CALL
vk_common_CopyAccelerationStructureToMemoryKHR(VkDevice _device,
                                               VkDeferredOperationKHR deferredOperation,
                                               const VkCopyAccelerationStructureToMemoryInfoKHR *pInfo)
{
   VK_FROM_HANDLE(vk_device, device, _device);
   UNREACHABLE("Unimplemented");
   return vk_error(device, VK_ERROR_FEATURE_NOT_PRESENT);
}
