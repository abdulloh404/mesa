/*
 * Copyright © 2026 Valve Corporation
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include "lvp_acceleration_structure.h"
#include "lvp_gamma_entrypoints.h"
#include "lvp_private.h"

#include "vk_acceleration_structure.h"
#include "vk_common_entrypoints.h"
#include "vk_object.h"

#include "util/gamma_format.h"
#include "util/macros.h"
#include "util/u_process.h"

static int
accel_struct_entry_cmp(const void *a, const void *b)
{
   struct hash_entry *entry_a = *(struct hash_entry *const *)a;
   struct hash_entry *entry_b = *(struct hash_entry *const *)b;
   const struct vk_acceleration_structure_dump_entry *s_a = entry_a->data;
   const struct vk_acceleration_structure_dump_entry *s_b = entry_b->data;

   return s_a->address > s_b->address ? 1 : s_a->address < s_b->address ? -1 : 0;
}

static void *
rra_map_accel_struct_data(VkDevice device, struct hash_entry **entries, uint32_t i)
{
   struct vk_acceleration_structure_dump_entry *data = entries[i]->data;
   if (lvp_GetEventStatus(device, data->build_event) != VK_EVENT_SET)
      return NULL;

   VkMemoryMapInfo memory_map_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_MAP_INFO,
      .memory = data->buffer->memory,
      .size = VK_WHOLE_SIZE,
   };
   void *mapped_data;

   lvp_MapMemory2KHR(device, &memory_map_info, &mapped_data);
   return mapped_data;
}

static void
rra_unmap_accel_struct_data(VkDevice device, struct hash_entry **entries, uint32_t i)
{
   struct vk_acceleration_structure_dump_entry *data = entries[i]->data;

   VkMemoryUnmapInfo unmap_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_UNMAP_INFO,
      .memory = data->buffer->memory,
   };

   lvp_UnmapMemory2KHR(device, &unmap_info);
}

static void
gamma_dump_acceleration_structure(struct vk_acceleration_structure *accel_struct,
                                  struct vk_acceleration_structure_dump_entry *accel_struct_data, uint8_t *data, FILE *output)
{
   struct lvp_bvh_header *lvp_header = (struct lvp_bvh_header *)data;

   const char *name = vk_object_base_name(&accel_struct->base);

   uint64_t geometry_info_size = lvp_header->geometry_count * sizeof(struct gamma_acceleration_structure_geometry_info);

   struct gamma_chunk_header chunk_header = {
      .type = gamma_chunk_type_acceleration_structure,
      .size = sizeof(struct gamma_acceleration_structure_header) + geometry_info_size + strlen(name) + lvp_header->bvh_size,
   };
   fwrite(&chunk_header, sizeof(chunk_header), 1, output);

   struct gamma_acceleration_structure_header header = {
      .address = vk_acceleration_structure_get_va(accel_struct),
      .allocated_size = accel_struct_data->size,
      .compacted_size = lvp_header->compacted_size,
      .type = lvp_header->type,
      .geometry_type = lvp_header->geometry_type,
      .geometry_count = lvp_header->geometry_count,
      .build_flags = lvp_header->build_flags,
      .name_size = strlen(name),
   };
   fwrite(&header, sizeof(header), 1, output);

   struct gamma_acceleration_structure_geometry_info *geometry_infos = (void *)(data + lvp_header->geometry_infos_offset);
   fwrite(geometry_infos, geometry_info_size, 1, output);

   fwrite(name, strlen(name), 1, output);

   fwrite(data, lvp_header->bvh_size, 1, output);
}

static VkResult
lvp_gamma_dump_trace(VkQueue vk_queue, char *filename)
{
   VK_FROM_HANDLE(lvp_queue, queue, vk_queue);
   struct lvp_device *device = lvp_queue_device(queue);
   VkDevice vk_device = lvp_device_to_handle(device);

   VkResult result = vk_common_DeviceWaitIdle(vk_device);
   if (result != VK_SUCCESS)
      return result;

   struct hash_entry **hash_entries = NULL;
   FILE *file = NULL;
   struct set *used_blas = NULL;

   uint32_t struct_count = _mesa_hash_table_num_entries(&device->gamma.dump.accel_structs);

   hash_entries = malloc(sizeof(*hash_entries) * struct_count);
   if (!hash_entries) {
      result = VK_ERROR_OUT_OF_HOST_MEMORY;
      goto cleanup;
   }

   file = fopen(filename, "w");
   if (!file) {
      result = VK_ERROR_OUT_OF_HOST_MEMORY;
      goto cleanup;
   }

   struct hash_entry *last_entry = NULL;
   for (unsigned i = 0; (last_entry = _mesa_hash_table_next_entry(&device->gamma.dump.accel_structs, last_entry)); ++i)
      hash_entries[i] = last_entry;

   qsort(hash_entries, struct_count, sizeof(*hash_entries), accel_struct_entry_cmp);

   used_blas = _mesa_set_create(NULL, _mesa_hash_u64, _mesa_key_u64_equal);
   if (!used_blas)
      goto cleanup;

   struct gamma_header header = {
      .version = 0,
      .driver = gamma_driver_lavapipe,
      .chunk_count = struct_count,
   };
   fwrite(&header, sizeof(header), 1, file);

   for (unsigned i = 0; i < struct_count; i++) {
      struct vk_acceleration_structure_dump_entry *data = hash_entries[i]->data;
      void *mapped_data = rra_map_accel_struct_data(vk_device, hash_entries, i);
      if (!mapped_data)
         continue;

      gamma_dump_acceleration_structure((void *)hash_entries[i]->key, data, mapped_data, file);

      rra_unmap_accel_struct_data(vk_device, hash_entries, i);
   }

   result = VK_SUCCESS;
cleanup:
   if (file)
      fclose(file);

   _mesa_set_destroy(used_blas, NULL);
   free(hash_entries);
   return result;
}

VKAPI_ATTR VkResult VKAPI_CALL
lvp_gamma_QueuePresentKHR(VkQueue _queue, const VkPresentInfoKHR *pPresentInfo)
{
   VK_FROM_HANDLE(lvp_queue, queue, _queue);
   struct lvp_device *device = lvp_queue_device(queue);
   struct lvp_instance *instance = container_of(device->vk.physical->instance, struct lvp_instance, vk);

   if (device->gamma.triggered) {
      device->gamma.triggered = false;

      if (_mesa_hash_table_num_entries(&device->gamma.dump.accel_structs) == 0) {
         fprintf(stderr, "lvp: No acceleration structures captured, not saving gamma trace.\n");
      } else {
         struct tm now;
         char filename[2048];
         time_t t = time(NULL);
         os_localtime(&t, &now);
         if (instance->vk.trace_mode & LVP_TRACE_MODE_GAMMA) {
            snprintf(filename, sizeof(filename), "/tmp/%s_%04d.%02d.%02d_%02d.%02d.%02d.gamma", util_get_process_name(),
                     1900 + now.tm_year, now.tm_mon + 1, now.tm_mday, now.tm_hour, now.tm_min, now.tm_sec);

            VkResult result = lvp_gamma_dump_trace(_queue, filename);
            if (result == VK_SUCCESS)
               fprintf(stderr, "lvp: gamma capture saved to '%s'\n", filename);
            else
               fprintf(stderr, "lvp: Failed to save gamma capture!\n");
         }
      }
   }

   VkResult result = device->gamma.dispatch.QueuePresentKHR(_queue, pPresentInfo);
   if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
      return result;

   vk_acceleration_structure_dump_free_dead(&device->gamma.dump, &device->vk);

   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
lvp_gamma_CreateAccelerationStructureKHR(VkDevice _device, const VkAccelerationStructureCreateInfoKHR *pCreateInfo,
                                   const VkAllocationCallbacks *pAllocator,
                                   VkAccelerationStructureKHR *pAccelerationStructure)
{
   VK_FROM_HANDLE(lvp_device, device, _device);
   VK_FROM_HANDLE(lvp_buffer, buffer, pCreateInfo->buffer);

   VkResult result = device->gamma.dispatch.CreateAccelerationStructureKHR(_device, pCreateInfo, pAllocator,
                                                                               pAccelerationStructure);
   if (result != VK_SUCCESS)
      return result;

   VK_FROM_HANDLE(vk_acceleration_structure, structure, *pAccelerationStructure);
   VkDeviceAddress va = buffer->bo ? vk_acceleration_structure_get_va(structure) : 0;
   result = vk_acceleration_structure_dump_handle_create(&device->gamma.dump, _device, va, pCreateInfo->type,
                                                         *pAccelerationStructure);

   if (result != VK_SUCCESS) {
      device->gamma.dispatch.DestroyAccelerationStructureKHR(_device, *pAccelerationStructure, pAllocator);
      *pAccelerationStructure = VK_NULL_HANDLE;
   }

   return result;
}

VKAPI_ATTR VkResult VKAPI_CALL
lvp_gamma_CreateAccelerationStructure2KHR(VkDevice _device, const VkAccelerationStructureCreateInfo2KHR *pCreateInfo,
                                    const VkAllocationCallbacks *pAllocator,
                                    VkAccelerationStructureKHR *pAccelerationStructure)
{
   VK_FROM_HANDLE(lvp_device, device, _device);

   VkResult result = device->gamma.dispatch.CreateAccelerationStructure2KHR(_device, pCreateInfo, pAllocator,
                                                                                pAccelerationStructure);
   if (result != VK_SUCCESS)
      return result;

   result = vk_acceleration_structure_dump_handle_create(
      &device->gamma.dump, _device, pCreateInfo->addressRange.address, pCreateInfo->type, *pAccelerationStructure);

   if (result != VK_SUCCESS) {
      device->gamma.dispatch.DestroyAccelerationStructureKHR(_device, *pAccelerationStructure, pAllocator);
      *pAccelerationStructure = VK_NULL_HANDLE;
   }

   return result;
}

VKAPI_ATTR void VKAPI_CALL
lvp_gamma_CmdBuildAccelerationStructuresKHR(VkCommandBuffer commandBuffer, uint32_t infoCount,
                                      const VkAccelerationStructureBuildGeometryInfoKHR *pInfos,
                                      const VkAccelerationStructureBuildRangeInfoKHR *const *ppBuildRangeInfos)
{
   VK_FROM_HANDLE(lvp_cmd_buffer, cmd_buffer, commandBuffer);
   struct lvp_device *device = lvp_cmd_buffer_device(cmd_buffer);

   for (uint32_t i = 0; i < infoCount; i++) {
      VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, pInfos[i].dstAccelerationStructure);
      if (accel_struct->buffer) {
         struct lvp_buffer *buffer = container_of(accel_struct->buffer, struct lvp_buffer, vk);
         simple_mtx_lock(&device->bda_lock);
         _mesa_hash_table_insert(&device->bda, buffer->map, buffer);
         simple_mtx_unlock(&device->bda_lock);
      }
   }

   device->gamma.dispatch.CmdBuildAccelerationStructuresKHR(commandBuffer, infoCount, pInfos, ppBuildRangeInfos);

   vk_acceleration_structure_dump_handle_build(&device->gamma.dump, &cmd_buffer->vk, pInfos, infoCount,
                                               ppBuildRangeInfos);
}

VKAPI_ATTR void VKAPI_CALL
lvp_gamma_CmdCopyAccelerationStructureKHR(VkCommandBuffer commandBuffer, const VkCopyAccelerationStructureInfoKHR *pInfo)
{
   VK_FROM_HANDLE(lvp_cmd_buffer, cmd_buffer, commandBuffer);
   struct lvp_device *device = lvp_cmd_buffer_device(cmd_buffer);

   VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, pInfo->dst);
   if (accel_struct->buffer) {
      struct lvp_buffer *buffer = container_of(accel_struct->buffer, struct lvp_buffer, vk);
      simple_mtx_lock(&device->bda_lock);
      _mesa_hash_table_insert(&device->bda, buffer->map, buffer);
      simple_mtx_unlock(&device->bda_lock);
   }

   device->gamma.dispatch.CmdCopyAccelerationStructureKHR(commandBuffer, pInfo);

   vk_acceleration_structure_dump_handle_copy(&device->gamma.dump, &cmd_buffer->vk, pInfo);
}

VKAPI_ATTR void VKAPI_CALL
lvp_gamma_CmdCopyMemoryToAccelerationStructureKHR(VkCommandBuffer commandBuffer,
                                            const VkCopyMemoryToAccelerationStructureInfoKHR *pInfo)
{
   VK_FROM_HANDLE(lvp_cmd_buffer, cmd_buffer, commandBuffer);
   struct lvp_device *device = lvp_cmd_buffer_device(cmd_buffer);

   VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, pInfo->dst);
   if (accel_struct->buffer) {
      struct lvp_buffer *buffer = container_of(accel_struct->buffer, struct lvp_buffer, vk);
      simple_mtx_lock(&device->bda_lock);
      _mesa_hash_table_insert(&device->bda, buffer->map, buffer);
      simple_mtx_unlock(&device->bda_lock);
   }

   device->gamma.dispatch.CmdCopyMemoryToAccelerationStructureKHR(commandBuffer, pInfo);

   vk_acceleration_structure_dump_handle_deserialize(&device->gamma.dump, &cmd_buffer->vk, pInfo);
}

VKAPI_ATTR void VKAPI_CALL
lvp_gamma_DestroyAccelerationStructureKHR(VkDevice _device, VkAccelerationStructureKHR _structure,
                                    const VkAllocationCallbacks *pAllocator)
{
   if (!_structure)
      return;

   VK_FROM_HANDLE(lvp_device, device, _device);

   vk_acceleration_structure_dump_handle_destroy(&device->gamma.dump, _structure);

   device->gamma.dispatch.DestroyAccelerationStructureKHR(_device, _structure, pAllocator);
}
