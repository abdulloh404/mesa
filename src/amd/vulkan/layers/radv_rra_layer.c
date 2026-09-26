/*
 * Copyright © 2022 Friedrich Vock
 *
 * SPDX-License-Identifier: MIT
 */

#include "meta/radv_meta.h"
#include "tools/radv_debug.h"
#include "tools/radv_gamma.h"
#include "tools/radv_rra.h"
#include "util/u_process.h"
#include "radv_device.h"
#include "radv_event.h"
#include "radv_physical_device.h"
#include "vk_acceleration_structure.h"

VKAPI_ATTR VkResult VKAPI_CALL
rra_QueuePresentKHR(VkQueue _queue, const VkPresentInfoKHR *pPresentInfo)
{
   VK_FROM_HANDLE(radv_queue, queue, _queue);
   struct radv_device *device = radv_queue_device(queue);
   struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_instance *instance = radv_physical_device_instance(pdev);

   if (device->rra_trace.triggered) {
      device->rra_trace.triggered = false;

      if (_mesa_hash_table_num_entries(&device->rra_trace.vk.accel_structs) == 0) {
         fprintf(stderr, "radv: No acceleration structures captured, not saving RRA trace.\n");
      } else {
         struct tm now;
         char filename[2048];
         time_t t = time(NULL);
         os_localtime(&t, &now);
         if (instance->vk.trace_mode & RADV_TRACE_MODE_GAMMA) {
            snprintf(filename, sizeof(filename), "/tmp/%s_%04d.%02d.%02d_%02d.%02d.%02d.gamma", util_get_process_name(),
                     1900 + now.tm_year, now.tm_mon + 1, now.tm_mday, now.tm_hour, now.tm_min, now.tm_sec);

            VkResult result = radv_gamma_dump_trace(_queue, filename);
            if (result == VK_SUCCESS)
               fprintf(stderr, "radv: gamma capture saved to '%s'\n", filename);
            else
               fprintf(stderr, "radv: Failed to save gamma capture!\n");
         }
         if (instance->vk.trace_mode & RADV_TRACE_MODE_RRA) {
            snprintf(filename, sizeof(filename), "/tmp/%s_%04d.%02d.%02d_%02d.%02d.%02d.rra", util_get_process_name(),
                     1900 + now.tm_year, now.tm_mon + 1, now.tm_mday, now.tm_hour, now.tm_min, now.tm_sec);

            VkResult result = radv_rra_dump_trace(_queue, filename);
            if (result == VK_SUCCESS)
               fprintf(stderr, "radv: RRA capture saved to '%s'\n", filename);
            else
               fprintf(stderr, "radv: Failed to save RRA capture!\n");
         }
      }
   }

   VkResult result = device->layer_dispatch.rra.QueuePresentKHR(_queue, pPresentInfo);
   if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
      return result;

   VkDevice _device = radv_device_to_handle(device);
   radv_rra_trace_clear_ray_history(_device, &device->rra_trace);

   if (device->rra_trace.triggered && device->rra_trace.ray_history_addr) {
      result = device->layer_dispatch.rra.DeviceWaitIdle(_device);
      if (result != VK_SUCCESS)
         return result;

      struct radv_ray_history_header *header = device->rra_trace.ray_history_buffer.map;
      header->offset = sizeof(struct radv_ray_history_header);
      header->wave_id = 0;
   }

   vk_acceleration_structure_dump_free_dead(&device->rra_trace.vk, &device->vk);

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
rra_CreateAccelerationStructureKHR(VkDevice _device, const VkAccelerationStructureCreateInfoKHR *pCreateInfo,
                                   const VkAllocationCallbacks *pAllocator,
                                   VkAccelerationStructureKHR *pAccelerationStructure)
{
   VK_FROM_HANDLE(radv_device, device, _device);
   VK_FROM_HANDLE(radv_buffer, buffer, pCreateInfo->buffer);

   VkResult result = device->layer_dispatch.rra.CreateAccelerationStructureKHR(_device, pCreateInfo, pAllocator,
                                                                               pAccelerationStructure);
   if (result != VK_SUCCESS)
      return result;

   VK_FROM_HANDLE(vk_acceleration_structure, structure, *pAccelerationStructure);
   VkDeviceAddress va = buffer->bo ? vk_acceleration_structure_get_va(structure) : 0;
   result = vk_acceleration_structure_dump_handle_create(&device->rra_trace.vk, _device, va, pCreateInfo->type,
                                                         *pAccelerationStructure);

   if (result != VK_SUCCESS) {
      device->layer_dispatch.rra.DestroyAccelerationStructureKHR(_device, *pAccelerationStructure, pAllocator);
      *pAccelerationStructure = VK_NULL_HANDLE;
   }

   if (va)
      _mesa_hash_table_u64_insert(device->rra_trace.accel_struct_vas, va, structure);

   return result;
}

VKAPI_ATTR VkResult VKAPI_CALL
rra_CreateAccelerationStructure2KHR(VkDevice _device, const VkAccelerationStructureCreateInfo2KHR *pCreateInfo,
                                    const VkAllocationCallbacks *pAllocator,
                                    VkAccelerationStructureKHR *pAccelerationStructure)
{
   VK_FROM_HANDLE(radv_device, device, _device);

   VkResult result = device->layer_dispatch.rra.CreateAccelerationStructure2KHR(_device, pCreateInfo, pAllocator,
                                                                                pAccelerationStructure);
   if (result != VK_SUCCESS)
      return result;

   result = vk_acceleration_structure_dump_handle_create(
      &device->rra_trace.vk, _device, pCreateInfo->addressRange.address, pCreateInfo->type, *pAccelerationStructure);

   if (result != VK_SUCCESS) {
      device->layer_dispatch.rra.DestroyAccelerationStructureKHR(_device, *pAccelerationStructure, pAllocator);
      *pAccelerationStructure = VK_NULL_HANDLE;
   }

   if (pCreateInfo->addressRange.address && *pAccelerationStructure) {
      _mesa_hash_table_u64_insert(device->rra_trace.accel_struct_vas, pCreateInfo->addressRange.address,
                                  vk_acceleration_structure_from_handle(*pAccelerationStructure));
   }

   return result;
}

VKAPI_ATTR void VKAPI_CALL
rra_CmdBuildAccelerationStructuresKHR(VkCommandBuffer commandBuffer, uint32_t infoCount,
                                      const VkAccelerationStructureBuildGeometryInfoKHR *pInfos,
                                      const VkAccelerationStructureBuildRangeInfoKHR *const *ppBuildRangeInfos)
{
   VK_FROM_HANDLE(radv_cmd_buffer, cmd_buffer, commandBuffer);
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);

   device->layer_dispatch.rra.CmdBuildAccelerationStructuresKHR(commandBuffer, infoCount, pInfos, ppBuildRangeInfos);

   vk_acceleration_structure_dump_handle_build(&device->rra_trace.vk, &cmd_buffer->vk, pInfos, infoCount,
                                               ppBuildRangeInfos);

   for (uint32_t i = 0; i < infoCount; i++) {
      VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, pInfos[i].dstAccelerationStructure);
      _mesa_hash_table_u64_insert(device->rra_trace.accel_struct_vas, vk_acceleration_structure_get_va(accel_struct),
                                  accel_struct);
   }
}

VKAPI_ATTR void VKAPI_CALL
rra_CmdCopyAccelerationStructureKHR(VkCommandBuffer commandBuffer, const VkCopyAccelerationStructureInfoKHR *pInfo)
{
   VK_FROM_HANDLE(radv_cmd_buffer, cmd_buffer, commandBuffer);
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);

   device->layer_dispatch.rra.CmdCopyAccelerationStructureKHR(commandBuffer, pInfo);

   vk_acceleration_structure_dump_handle_copy(&device->rra_trace.vk, &cmd_buffer->vk, pInfo);

   VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, pInfo->dst);
   _mesa_hash_table_u64_insert(device->rra_trace.accel_struct_vas, vk_acceleration_structure_get_va(accel_struct),
                               accel_struct);
}

VKAPI_ATTR void VKAPI_CALL
rra_CmdCopyMemoryToAccelerationStructureKHR(VkCommandBuffer commandBuffer,
                                            const VkCopyMemoryToAccelerationStructureInfoKHR *pInfo)
{
   VK_FROM_HANDLE(radv_cmd_buffer, cmd_buffer, commandBuffer);
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);

   device->layer_dispatch.rra.CmdCopyMemoryToAccelerationStructureKHR(commandBuffer, pInfo);

   vk_acceleration_structure_dump_handle_deserialize(&device->rra_trace.vk, &cmd_buffer->vk, pInfo);

   VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, pInfo->dst);
   _mesa_hash_table_u64_insert(device->rra_trace.accel_struct_vas, vk_acceleration_structure_get_va(accel_struct),
                               accel_struct);
}

VKAPI_ATTR void VKAPI_CALL
rra_DestroyAccelerationStructureKHR(VkDevice _device, VkAccelerationStructureKHR _structure,
                                    const VkAllocationCallbacks *pAllocator)
{
   if (!_structure)
      return;

   VK_FROM_HANDLE(radv_device, device, _device);

   vk_acceleration_structure_dump_handle_destroy(&device->rra_trace.vk, _structure);

   device->layer_dispatch.rra.DestroyAccelerationStructureKHR(_device, _structure, pAllocator);
}

VKAPI_ATTR VkResult VKAPI_CALL
rra_QueueSubmit2KHR(VkQueue _queue, uint32_t submitCount, const VkSubmitInfo2 *pSubmits, VkFence _fence)
{
   VK_FROM_HANDLE(radv_queue, queue, _queue);
   struct radv_device *device = radv_queue_device(queue);

   VkResult result = device->layer_dispatch.rra.QueueSubmit2KHR(_queue, submitCount, pSubmits, _fence);
   if (result != VK_SUCCESS)
      return result;

   if (radv_bvh_stats_file()) {
      result = radv_dump_bvh_stats(_queue);
      if (result != VK_SUCCESS)
         return result;
   }

   if (!device->rra_trace.triggered)
      return result;

   uint32_t total_trace_count = 0;

   simple_mtx_lock(&device->rra_trace.data_mtx);

   for (uint32_t submit_index = 0; submit_index < submitCount; submit_index++) {
      for (uint32_t i = 0; i < pSubmits[submit_index].commandBufferInfoCount; i++) {
         VK_FROM_HANDLE(radv_cmd_buffer, cmd_buffer, pSubmits[submit_index].pCommandBufferInfos[i].commandBuffer);
         uint32_t trace_count =
            util_dynarray_num_elements(&cmd_buffer->ray_history, struct radv_rra_ray_history_data *);
         if (!trace_count)
            continue;

         total_trace_count += trace_count;
         util_dynarray_append_dynarray(&device->rra_trace.ray_history, &cmd_buffer->ray_history);
      }
   }

   if (!total_trace_count) {
      simple_mtx_unlock(&device->rra_trace.data_mtx);
      return result;
   }

   result = device->layer_dispatch.rra.DeviceWaitIdle(radv_device_to_handle(device));

   struct radv_ray_history_header *header = device->rra_trace.ray_history_buffer.map;
   header->submit_base_index += total_trace_count;

   simple_mtx_unlock(&device->rra_trace.data_mtx);

   return result;
}
