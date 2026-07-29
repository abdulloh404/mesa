/*
 * Copyright © 2025 LunarG, Inc
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "vulkan/vulkan_core.h"

#include "kk_cmd_buffer.h"
#include "kk_descriptor_set_layout.h"
#include "kk_device.h"
#include "kk_entrypoints.h"
#include "kk_shader.h"

#include "kosmickrisp/bridge/mtl_bridge.h"

#include "vk_common_entrypoints.h"

/* Target upper bound for a ray tracing dispatch's scratch allocation.  A
 * launch can be far larger than the number of frames that fit here, so the
 * worker count is clamped to the budget.  One frame is still allocated when it
 * alone exceeds the budget. */
#define KK_RT_SCRATCH_BUDGET (16ull * 1024ull * 1024ull)

/* The generated MSL dereferences the per-worker frame as uint64_t, float2 and
 * float4, so every frame has to start naturally aligned. */
#define KK_RT_SCRATCH_STRIDE_ALIGN 16ull

static void
kk_flush_compute_state(struct kk_cmd_buffer *cmd)
{
   mtl_compute_encoder *encoder = cs_get_compute(cmd, true);

   // Fill Metal argument buffer with descriptor set addresses
   struct kk_descriptor_state *desc = &cmd->state.cs.descriptors;

   if (desc->push_dirty)
      kk_cmd_buffer_flush_push_descriptors(cmd, desc);
   if (desc->root_dirty)
      kk_upload_descriptor_root(cmd, VK_PIPELINE_BIND_POINT_COMPUTE);

   if (desc->root.addr)
      kk_cmd_bind_root_to_argument_table(cmd, desc->root.addr);

   mtl_compute_set_pipeline_state(
      encoder, cmd->state.shaders[MESA_SHADER_COMPUTE]->pipeline.cs);
}

static void
kk_predicate_compute(struct kk_cmd_buffer *cmd, uint64_t indirect_addr_out,
                     uint64_t indirect_addr_in)
{
   uint64_t cond_addr = cmd->state.cond_render.address;

   /* TODO_KOSMICKRISP: This can be accomplished more efficiently using device
    * generated commands, constructing an indirect command buffer on the GPU
    * which only contains the commands to run if the condition is true. For the
    * time being, we apply predicates by zeroing out disabled indirect data */
   struct kk_grid grid = kk_grid_1d(1u);
   if (cmd->state.cond_render.inverted) {
      libkk_predicate_indirect_eq_zero(cmd, grid, false, indirect_addr_out,
                                       indirect_addr_in, cond_addr, 3u, 3u);
   } else {
      libkk_predicate_indirect_neq_zero(cmd, grid, false, indirect_addr_out,
                                        indirect_addr_in, cond_addr, 3u, 3u);
   }
}

static void
kk_flush_rt_state(struct kk_cmd_buffer *cmd)
{
   mtl_compute_encoder *enc = cs_get_compute(cmd, true);
   struct kk_device *dev = kk_cmd_buffer_device(cmd);

   // Fill Metal argument buffer with descriptor set addresses
   struct kk_descriptor_state *desc = &cmd->state.rt.descriptors;

   if (desc->push_dirty)
      kk_cmd_buffer_flush_push_descriptors(cmd, desc);
   if (desc->root_dirty)
      kk_upload_descriptor_root(cmd, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR);

   if (desc->root.addr)
      mtl_set_address(cmd->argument_table, desc->root.addr, 0u);

   mtl_set_address(cmd->argument_table, dev->samplers.table.bo->gpu, 1u);

   mtl_compute_set_pipeline_state(enc, cmd->state.rt.pipeline_state);

   /* Bind the IFT as a Metal 4 resource at buffer index 2. */
   if (cmd->state.rt.intersection_table) {
      uint64_t resource_id =
         mtl_intersection_function_table_get_gpu_resource_id(
            cmd->state.rt.intersection_table);
      mtl_set_resource(cmd->argument_table, resource_id, 2u);
   }

   cmd->state.rt.dirty = 0u;
}

static bool
kk_ensure_rt_scratch(struct kk_cmd_buffer *cmd, size_t size)
{
   if (size == 0)
      return true;

   struct kk_device *dev = kk_cmd_buffer_device(cmd);
   struct kk_bo *scratch_bo = cmd->state.rt.scratch_bo;
   if (!scratch_bo || cmd->state.rt.scratch_bo_size < size) {
      /* The GPU may still use the old buffer for an earlier dispatch recorded
       * in this command buffer.
       */
      if (scratch_bo) {
         util_dynarray_append(&cmd->large_bos, scratch_bo);
         cmd->state.rt.scratch_bo = NULL;
         cmd->state.rt.scratch_bo_size = 0;
      }

      VkResult result =
         kk_alloc_bo(dev, &cmd->vk.base, size, 256u, &scratch_bo);
      if (result != VK_SUCCESS) {
         vk_command_buffer_set_error(&cmd->vk, result);
         return false;
      }

      cmd->state.rt.scratch_bo = scratch_bo;
      cmd->state.rt.scratch_bo_size = size;

      /* Nothing recorded so far can be using this allocation. */
      cmd->state.rt.scratch_hazard = false;
   }

   struct kk_descriptor_state *desc = &cmd->state.rt.descriptors;
   desc->root.rt.scratch_buffer_addr = scratch_bo->gpu;
   desc->root_dirty = true;
   return true;
}

/* Orders a dispatch that is about to consume the ray tracing scratch buffer
 * against every earlier dispatch that already wrote it. */
static void
kk_rt_scratch_acquire(struct kk_cmd_buffer *cmd, mtl_compute_encoder *encoder)
{
   if (!cmd->state.rt.scratch_hazard)
      return;

   mtl_barrier_after_encoder_stages(encoder, MTL_STAGE_DISPATCH,
                                    MTL_STAGE_DISPATCH);
   cmd->state.rt.scratch_hazard = false;
}

static void
kk_rt_scratch_release(struct kk_cmd_buffer *cmd)
{
   cmd->state.rt.scratch_hazard = cmd->state.rt.scratch_bo != NULL;
}

static size_t
kk_rt_scratch_stride(struct kk_cmd_buffer *cmd)
{
   assert(cmd->state.rt.pipeline && "Ray tracing pipeline must be bound");

   const struct kk_rt_pipeline *pipeline = cmd->state.rt.pipeline;
   size_t compiled_size =
      ALIGN_POT(pipeline->scratch_buffer_size, KK_RT_SCRATCH_STRIDE_ALIGN);
   if (compiled_size == 0)
      return 0;

   /* Only pipelines that declared the dynamic state consult the value the
    * application supplied; everything else uses the compiled layout. */
   if (!pipeline->dynamic_stack_size || !cmd->state.rt.stack_size_set)
      return compiled_size;

   /* Requests at or above the compiled layout cannot address any additional
    * data. */
   if (cmd->state.rt.stack_size >= compiled_size)
      return compiled_size;

   /* The application sizes its request from the group stack sizes the driver
    * reports, which do not include the hit attribute prefix the traversal
    * loop writes at the deepest callee frame.  Metal also requires the
    * per-worker frames to stay naturally aligned. */
   size_t requested_size =
      ALIGN_POT((size_t)cmd->state.rt.stack_size + KK_RAY_HIT_ATTRIBS_SIZE,
                KK_RT_SCRATCH_STRIDE_ALIGN);

   return MIN2(requested_size, compiled_size);
}

static size_t
kk_rt_worker_count(size_t scratch_per_thread)
{
   assert(scratch_per_thread > 0);

   return MAX2((size_t)1, (size_t)(KK_RT_SCRATCH_BUDGET / scratch_per_thread));
}

static void
kk_set_rt_scratch_stride(struct kk_cmd_buffer *cmd, size_t stride)
{
   struct kk_descriptor_state *desc = &cmd->state.rt.descriptors;
   desc->root_dirty |= desc->root.rt.scratch_buffer_stride != stride;
   desc->root.rt.scratch_buffer_stride = stride;
}

static bool
kk_prepare_rt_indirect_scratch(struct kk_cmd_buffer *cmd,
                               uint32_t *max_worker_threads)
{
   size_t scratch_per_thread = kk_rt_scratch_stride(cmd);
   kk_set_rt_scratch_stride(cmd, scratch_per_thread);

   *max_worker_threads = UINT32_MAX;
   if (scratch_per_thread == 0)
      return true;

   size_t worker_threads = kk_rt_worker_count(scratch_per_thread);
   *max_worker_threads = (uint32_t)MIN2(worker_threads, (size_t)UINT32_MAX);

   return kk_ensure_rt_scratch(cmd, scratch_per_thread * *max_worker_threads);
}

/* Stores the SBT device addresses and strides for shader access. The callable
 * region is optional, so a missing one reads as a zeroed region. */
static void
kk_set_rt_sbt_root(
   struct kk_descriptor_state *desc,
   const VkStridedDeviceAddressRegionKHR *pRaygenShaderBindingTable,
   const VkStridedDeviceAddressRegionKHR *pMissShaderBindingTable,
   const VkStridedDeviceAddressRegionKHR *pHitShaderBindingTable,
   const VkStridedDeviceAddressRegionKHR *pCallableShaderBindingTable)
{
   const VkDeviceAddress callable_addr =
      pCallableShaderBindingTable ? pCallableShaderBindingTable->deviceAddress
                                  : 0;

   desc->root_dirty |=
      desc->root.rt.sbt_raygen_addr != pRaygenShaderBindingTable->deviceAddress;
   desc->root_dirty |=
      desc->root.rt.sbt_miss_addr != pMissShaderBindingTable->deviceAddress;
   desc->root_dirty |=
      desc->root.rt.sbt_hit_addr != pHitShaderBindingTable->deviceAddress;
   desc->root_dirty |= desc->root.rt.sbt_callable_addr != callable_addr;

   desc->root.rt.sbt_raygen_addr = pRaygenShaderBindingTable->deviceAddress;
   desc->root.rt.sbt_miss_addr = pMissShaderBindingTable->deviceAddress;
   desc->root.rt.sbt_hit_addr = pHitShaderBindingTable->deviceAddress;
   desc->root.rt.sbt_callable_addr = callable_addr;

   desc->root.rt.sbt_raygen_rec_stride = pRaygenShaderBindingTable->stride;
   desc->root.rt.sbt_miss_rec_stride = pMissShaderBindingTable->stride;
   desc->root.rt.sbt_hit_rec_stride = pHitShaderBindingTable->stride;
   desc->root.rt.sbt_callable_rec_stride =
      pCallableShaderBindingTable ? pCallableShaderBindingTable->stride : 0;
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdDispatchBase(VkCommandBuffer commandBuffer, uint32_t baseGroupX,
                   uint32_t baseGroupY, uint32_t baseGroupZ,
                   uint32_t groupCountX, uint32_t groupCountY,
                   uint32_t groupCountZ)
{
   /* Metal validation dislikes empty disptaches */
   if (groupCountX * groupCountY * groupCountZ == 0)
      return;

   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);

   struct kk_descriptor_state *desc = &cmd->state.cs.descriptors;
   desc->root_dirty |= desc->root.cs.base_group[0] != baseGroupX;
   desc->root_dirty |= desc->root.cs.base_group[1] != baseGroupY;
   desc->root_dirty |= desc->root.cs.base_group[2] != baseGroupZ;
   desc->root.cs.base_group[0] = baseGroupX;
   desc->root.cs.base_group[1] = baseGroupY;
   desc->root.cs.base_group[2] = baseGroupZ;

   struct kk_shader *cs = cmd->state.shaders[MESA_SHADER_COMPUTE];
   struct mtl_size local_size = cs->info.cs.local_size;

   mtl_compute_encoder *encoder = cs_get_compute(cmd, true);
   if (cmd->state.cond_render.enabled) {
      /* Convert to indirect for predication */
      VkDispatchIndirectCommand indirect = {
         .x = groupCountX,
         .y = groupCountY,
         .z = groupCountZ,
      };
      struct kk_ptr patched =
         kk_pool_upload(cmd, &indirect, sizeof(indirect), 4u);
      if (unlikely(patched.gpu == 0)) {
         return;
      }

      kk_predicate_compute(cmd, patched.gpu, patched.gpu);

      /* Flush compute state after predication dispatch */
      kk_flush_compute_state(cmd);
      mtl_dispatch_threadgroups_with_indirect_buffer(encoder, patched.gpu,
                                                     local_size);
   } else {
      struct mtl_size grid_size = {
         .x = groupCountX * local_size.x,
         .y = groupCountY * local_size.y,
         .z = groupCountZ * local_size.z,
      };

      kk_flush_compute_state(cmd);
      mtl_dispatch_threads(encoder, grid_size, local_size);
   }
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdDispatchIndirect2KHR(VkCommandBuffer commandBuffer,
                           const VkDispatchIndirect2InfoKHR *pInfo)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);

   struct kk_descriptor_state *desc = &cmd->state.cs.descriptors;
   desc->root_dirty |= desc->root.cs.base_group[0] != 0;
   desc->root_dirty |= desc->root.cs.base_group[1] != 0;
   desc->root_dirty |= desc->root.cs.base_group[2] != 0;
   desc->root.cs.base_group[0] = 0;
   desc->root.cs.base_group[1] = 0;
   desc->root.cs.base_group[2] = 0;

   struct kk_shader *cs = cmd->state.shaders[MESA_SHADER_COMPUTE];
   struct mtl_size local_size = cs->info.cs.local_size;

   mtl_compute_encoder *encoder = cs_get_compute(cmd, true);
   if (cmd->state.cond_render.enabled) {
      struct kk_ptr patched =
         kk_pool_alloc(cmd, sizeof(VkDispatchIndirectCommand), 4u);
      if (unlikely(patched.gpu == 0)) {
         return;
      }

      kk_predicate_compute(cmd, patched.gpu, pInfo->addressRange.address);

      /* Flush compute state after predication dispatch */
      kk_flush_compute_state(cmd);
      mtl_dispatch_threadgroups_with_indirect_buffer(encoder, patched.gpu,
                                                     local_size);
   } else {
      kk_flush_compute_state(cmd);
      mtl_dispatch_threadgroups_with_indirect_buffer(
         encoder, pInfo->addressRange.address, local_size);
   }
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdTraceRaysKHR(
   VkCommandBuffer commandBuffer,
   const VkStridedDeviceAddressRegionKHR *pRaygenShaderBindingTable,
   const VkStridedDeviceAddressRegionKHR *pMissShaderBindingTable,
   const VkStridedDeviceAddressRegionKHR *pHitShaderBindingTable,
   const VkStridedDeviceAddressRegionKHR *pCallableShaderBindingTable,
   uint32_t width, uint32_t height, uint32_t depth)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);

   struct kk_descriptor_state *desc = &cmd->state.rt.descriptors;
   if (width == 0 || height == 0 || depth == 0)
      return;

   /* The fourth word is the worker count for each Metal dispatch.  The launch
    * is split into chunks so each worker handles one logical ray and the
    * bounded scratch allocation is reused between chunks.
    */
   struct kk_ptr launch_size = kk_pool_alloc(cmd, 16, 256u);
   if (unlikely(!launch_size.gpu))
      return;

   size_t scratch_per_thread = kk_rt_scratch_stride(cmd);
   kk_set_rt_scratch_stride(cmd, scratch_per_thread);

   size_t total_threads = (size_t)width * (size_t)height * (size_t)depth;
   size_t worker_threads = MIN2(total_threads, (size_t)UINT32_MAX);
   if (scratch_per_thread > 0) {
      worker_threads =
         MIN2(worker_threads, kk_rt_worker_count(scratch_per_thread));
      size_t total_scratch_size = scratch_per_thread * worker_threads;
      if (!kk_ensure_rt_scratch(cmd, total_scratch_size))
         return;
   }

   assert(worker_threads > 0 && worker_threads <= UINT32_MAX);
   uint32_t *dims = launch_size.cpu;
   dims[0] = width;
   dims[1] = height;
   dims[2] = depth;
   dims[3] = (uint32_t)worker_threads;

   // Point ray_launch_size_addr to this device buffer
   desc->root.rt.ray_launch_size_addr = launch_size.gpu;
   desc->root_dirty = true;

   kk_set_rt_sbt_root(desc, pRaygenShaderBindingTable, pMissShaderBindingTable,
                      pHitShaderBindingTable, pCallableShaderBindingTable);

   cmd->state.rt.local_size.x = 32;
   cmd->state.rt.local_size.y = 1;
   cmd->state.rt.local_size.z = 1;

   for (size_t launch_base = 0; launch_base < total_threads;
        launch_base += worker_threads) {
      size_t chunk_threads = MIN2(worker_threads, total_threads - launch_base);

      desc->root_dirty |= desc->root.rt.ray_launch_base != launch_base;
      desc->root_dirty |= desc->root.rt.ray_launch_count != chunk_threads;
      desc->root.rt.ray_launch_base = launch_base;
      desc->root.rt.ray_launch_count = chunk_threads;
      kk_flush_rt_state(cmd);

      struct mtl_size grid_size = {
         .x = MIN2(worker_threads, chunk_threads),
         .y = 1,
         .z = 1,
      };
      mtl_compute_encoder *enc = cs_get_compute(cmd, true);
      kk_rt_scratch_acquire(cmd, enc);
      mtl_dispatch_threads(enc, grid_size, cmd->state.rt.local_size);
      kk_rt_scratch_release(cmd);
   }
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdTraceRaysIndirectKHR(
   VkCommandBuffer commandBuffer,
   const VkStridedDeviceAddressRegionKHR *pRaygenShaderBindingTable,
   const VkStridedDeviceAddressRegionKHR *pMissShaderBindingTable,
   const VkStridedDeviceAddressRegionKHR *pHitShaderBindingTable,
   const VkStridedDeviceAddressRegionKHR *pCallableShaderBindingTable,
   VkDeviceAddress indirectDeviceAddress)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);
   struct kk_device *dev = kk_cmd_buffer_device(cmd);
   struct kk_descriptor_state *desc = &cmd->state.rt.descriptors;

   /* Flatten the Vulkan launch into one-dimensional Metal threadgroups. */
   cmd->state.rt.local_size.x = 32;
   cmd->state.rt.local_size.y = 1;
   cmd->state.rt.local_size.z = 1;

   uint32_t max_worker_threads;
   if (!kk_prepare_rt_indirect_scratch(cmd, &max_worker_threads))
      return;

   // Allocate output buffers for conversion shader
   struct kk_ptr mtl_indirect = kk_pool_alloc(cmd, 12, 256u);
   struct kk_ptr launch_size = kk_pool_alloc(cmd, 16, 256u);
   if (unlikely(!mtl_indirect.gpu || !launch_size.gpu))
      return;

   // Convert Vulkan indirect buffer format to Metal format using conversion
   // shader
   mtl_compute_encoder *encoder = cs_get_compute(cmd, true);

   mtl_compute_pipeline_state *conversion_pipeline =
      kk_device_lib_pipeline(dev, KK_LIB_CONVERT_TRACE_RAYS_INDIRECT);
   mtl_compute_set_pipeline_state(encoder, conversion_pipeline);

   /* Buffer[0] (In): Vulkan indirect buffer (VkTraceRaysIndirectCommandKHR) */
   mtl_set_address(cmd->argument_table, indirectDeviceAddress, 0u);

   /* Buffer[1] (Out): Metal indirect buffer
    * (MTLDispatchThreadgroupsIndirectArguments) */
   mtl_set_address(cmd->argument_table, mtl_indirect.gpu, 1u);

   /* Buffer[2] (Out): original Vulkan launch dimensions */
   mtl_set_address(cmd->argument_table, launch_size.gpu, 2u);

   /* Buffer[3] (In): Conversion params (threadgroup size) */
   struct {
      uint32_t threadgroup_size_x;
      uint32_t threadgroup_size_y;
      uint32_t threadgroup_size_z;
      uint32_t max_worker_threads;
   } params = {
      .threadgroup_size_x = cmd->state.rt.local_size.x,
      .threadgroup_size_y = cmd->state.rt.local_size.y,
      .threadgroup_size_z = cmd->state.rt.local_size.z,
      .max_worker_threads = max_worker_threads,
   };
   struct kk_ptr params_gpu =
      kk_pool_upload(cmd, &params, sizeof(params), 256u);
   if (unlikely(!params_gpu.gpu))
      return;
   mtl_set_address(cmd->argument_table, params_gpu.gpu, 3u);

   /* Dispatch conversion shader (single thread) */
   struct mtl_size grid_size = {.x = 1, .y = 1, .z = 1};
   struct mtl_size local_size = {.x = 1, .y = 1, .z = 1};
   mtl_dispatch_threads(encoder, grid_size, local_size);
   mtl_barrier_after_encoder_stages(encoder, MTL_STAGE_DISPATCH,
                                    MTL_STAGE_DISPATCH);

   kk_set_rt_sbt_root(desc, pRaygenShaderBindingTable, pMissShaderBindingTable,
                      pHitShaderBindingTable, pCallableShaderBindingTable);

   // Set ray_launch_size_addr to the GPU-produced indirect dimensions.
   desc->root.rt.ray_launch_size_addr = launch_size.gpu;
   desc->root.rt.ray_launch_base = 0;
   desc->root.rt.ray_launch_count = 0;
   desc->root_dirty = true;

   kk_flush_rt_state(cmd);

   // Get new encoder after state flush
   encoder = cs_get_compute(cmd, true);

   // Dispatch ray tracing using converted Metal indirect buffer
   kk_rt_scratch_acquire(cmd, encoder);
   mtl_dispatch_threadgroups_with_indirect_buffer(encoder, mtl_indirect.gpu,
                                                  cmd->state.rt.local_size);
   kk_rt_scratch_release(cmd);
}

VKAPI_ATTR void VKAPI_CALL
kk_CmdTraceRaysIndirect2KHR(VkCommandBuffer commandBuffer,
                            VkDeviceAddress indirectDeviceAddress)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);
   struct kk_device *dev = kk_cmd_buffer_device(cmd);
   struct kk_descriptor_state *desc = &cmd->state.rt.descriptors;

   cmd->state.rt.local_size.x = 32;
   cmd->state.rt.local_size.y = 1;
   cmd->state.rt.local_size.z = 1;

   uint32_t max_worker_threads;
   if (!kk_prepare_rt_indirect_scratch(cmd, &max_worker_threads))
      return;

   struct kk_ptr mtl_indirect = kk_pool_alloc(cmd, 12, 256u);
   struct kk_ptr launch_size = kk_pool_alloc(cmd, 16, 256u);
   if (unlikely(!mtl_indirect.gpu || !launch_size.gpu))
      return;

   desc->root.rt.ray_launch_size_addr = launch_size.gpu;
   desc->root.rt.ray_launch_base = 0;
   desc->root.rt.ray_launch_count = 0;
   desc->root_dirty = true;

   /* Upload the complete root first.  The conversion shader patches the SBT
    * fields in that GPU copy without reading GPU-written indirect data on the
    * CPU timeline.
    */
   kk_flush_rt_state(cmd);
   uint64_t root_addr = desc->root.addr;
   if (unlikely(!root_addr))
      return;

   mtl_compute_encoder *encoder = cs_get_compute(cmd, true);
   mtl_compute_pipeline_state *conversion_pipeline =
      kk_device_lib_pipeline(dev, KK_LIB_CONVERT_TRACE_RAYS_INDIRECT2);
   mtl_compute_set_pipeline_state(encoder, conversion_pipeline);

   mtl_set_address(cmd->argument_table, indirectDeviceAddress, 0u);
   mtl_set_address(cmd->argument_table, mtl_indirect.gpu, 1u);
   mtl_set_address(cmd->argument_table, launch_size.gpu, 2u);

   struct {
      uint32_t threadgroup_size_x;
      uint32_t max_worker_threads;
      uint32_t raygen_address_offset;
      uint32_t miss_address_offset;
      uint32_t hit_address_offset;
      uint32_t callable_address_offset;
      uint32_t raygen_stride_offset;
      uint32_t miss_stride_offset;
      uint32_t hit_stride_offset;
      uint32_t callable_stride_offset;
   } params = {
      .threadgroup_size_x = cmd->state.rt.local_size.x,
      .max_worker_threads = max_worker_threads,
      .raygen_address_offset =
         offsetof(struct kk_root_descriptor_table, rt.sbt_raygen_addr),
      .miss_address_offset =
         offsetof(struct kk_root_descriptor_table, rt.sbt_miss_addr),
      .hit_address_offset =
         offsetof(struct kk_root_descriptor_table, rt.sbt_hit_addr),
      .callable_address_offset =
         offsetof(struct kk_root_descriptor_table, rt.sbt_callable_addr),
      .raygen_stride_offset =
         offsetof(struct kk_root_descriptor_table, rt.sbt_raygen_rec_stride),
      .miss_stride_offset =
         offsetof(struct kk_root_descriptor_table, rt.sbt_miss_rec_stride),
      .hit_stride_offset =
         offsetof(struct kk_root_descriptor_table, rt.sbt_hit_rec_stride),
      .callable_stride_offset =
         offsetof(struct kk_root_descriptor_table, rt.sbt_callable_rec_stride),
   };
   struct kk_ptr params_gpu =
      kk_pool_upload(cmd, &params, sizeof(params), 256u);
   if (unlikely(!params_gpu.gpu))
      return;
   mtl_set_address(cmd->argument_table, params_gpu.gpu, 3u);
   mtl_set_address(cmd->argument_table, root_addr, 4u);

   struct mtl_size conversion_grid = {.x = 1, .y = 1, .z = 1};
   struct mtl_size conversion_local = {.x = 1, .y = 1, .z = 1};
   mtl_dispatch_threads(encoder, conversion_grid, conversion_local);
   mtl_barrier_after_encoder_stages(encoder, MTL_STAGE_DISPATCH,
                                    MTL_STAGE_DISPATCH);

   /* Restore the ray-tracing pipeline and root binding after conversion. */
   kk_flush_rt_state(cmd);
   encoder = cs_get_compute(cmd, true);
   kk_rt_scratch_acquire(cmd, encoder);
   mtl_dispatch_threadgroups_with_indirect_buffer(encoder, mtl_indirect.gpu,
                                                  cmd->state.rt.local_size);
   kk_rt_scratch_release(cmd);
}
