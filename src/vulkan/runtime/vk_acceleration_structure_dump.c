/*
 * Copyright © 2022 Natalie Vock
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "vk_acceleration_structure_dump.h"
#include "vk_acceleration_structure.h"
#include "vk_command_buffer.h"
#include "vk_device.h"
#include "vk_physical_device.h"

#include "util/set.h"

static void
vk_ref_counted_buffer_finish(struct vk_ref_counted_buffer *buffer, struct vk_device *device)
{
   device->dispatch_table.DestroyBuffer(vk_device_to_handle(device), buffer->buffer, NULL);
   device->dispatch_table.FreeMemory(vk_device_to_handle(device), buffer->memory, NULL);
}

static VkResult
vk_ref_counted_buffer_init(struct vk_ref_counted_buffer *buffer, struct vk_device *device, uint64_t size)
{
   VkMemoryPropertyFlags memory_property_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                  VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
   uint32_t memory_type_index = 0;
   VkPhysicalDeviceMemoryProperties mem_properties;
   device->physical->dispatch_table.GetPhysicalDeviceMemoryProperties(vk_physical_device_to_handle(device->physical), &mem_properties);

   for (uint32_t i = 0; i < mem_properties.memoryTypeCount; ++i) {
      if (mem_properties.memoryTypes[i].propertyFlags == memory_property_flags) {
         memory_type_index = i;
         break;
      }
   }

   memset(buffer, 0, sizeof(*buffer));
   buffer->ref_cnt = 1;

   VkResult result;

   VkBufferCreateInfo buffer_create_info = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .pNext =
         &(VkBufferUsageFlags2CreateInfo){
            .sType = VK_STRUCTURE_TYPE_BUFFER_USAGE_FLAGS_2_CREATE_INFO,
            .usage = VK_BUFFER_USAGE_2_TRANSFER_DST_BIT,
         },
      .size = size,
   };
   result = device->dispatch_table.CreateBuffer(vk_device_to_handle(device), &buffer_create_info, NULL, &buffer->buffer);
   if (result != VK_SUCCESS)
      return result;

   VkDeviceBufferMemoryRequirements buffer_mem_req_info = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_BUFFER_MEMORY_REQUIREMENTS,
      .pCreateInfo = &buffer_create_info,
   };
   VkMemoryRequirements2 mem_reqs = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2,
   };
   device->dispatch_table.GetDeviceBufferMemoryRequirements(vk_device_to_handle(device), &buffer_mem_req_info, &mem_reqs);

   VkMemoryAllocateInfo alloc_info = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = mem_reqs.memoryRequirements.size,
      .memoryTypeIndex = memory_type_index,
   };
   result = device->dispatch_table.AllocateMemory(vk_device_to_handle(device), &alloc_info, NULL, &buffer->memory);
   if (result != VK_SUCCESS)
      goto fail;

   VkBindBufferMemoryInfo bind_info = {
      .sType = VK_STRUCTURE_TYPE_BIND_BUFFER_MEMORY_INFO,
      .buffer = buffer->buffer,
      .memory = buffer->memory,
   };
   result = device->dispatch_table.BindBufferMemory2(vk_device_to_handle(device), 1, &bind_info);
   if (result != VK_SUCCESS)
      goto fail;

   VkBufferDeviceAddressInfo bda_info = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
      .buffer = buffer->buffer,
   };
   buffer->address = device->dispatch_table.GetBufferDeviceAddress(vk_device_to_handle(device), &bda_info);

   return result;

fail:
   vk_ref_counted_buffer_finish(buffer, device);
   return result;
}

static void
vk_ref_counted_buffer_ref(struct vk_ref_counted_buffer *buffer)
{
   assert(buffer->ref_cnt >= 1);
   p_atomic_inc(&buffer->ref_cnt);
}

static void
vk_ref_counted_buffer_unref(struct vk_ref_counted_buffer *buffer, struct vk_device *device)
{
   if (p_atomic_dec_zero(&buffer->ref_cnt))
      vk_ref_counted_buffer_finish(buffer, device);
}

void
vk_acceleration_structure_dump_init(struct vk_acceleration_structure_dump *dump)
{
   memset(dump, 0, sizeof(struct vk_acceleration_structure_dump));

   _mesa_hash_table_init(&dump->accel_structs, NULL, _mesa_hash_pointer, _mesa_key_pointer_equal);
   _mesa_hash_table_init(&dump->referenced_buffers, NULL, _mesa_hash_pointer, _mesa_key_pointer_equal);
}

static void
vk_destroy_rra_accel_struct_data(struct vk_acceleration_structure_dump_entry *data, struct vk_device *device)
{
   if (data->buffer)
      vk_ref_counted_buffer_unref(data->buffer, device);

   device->dispatch_table.DestroyEvent(vk_device_to_handle(device), data->build_event, NULL);

   free(data);
}

void
vk_acceleration_structure_dump_finish(struct vk_acceleration_structure_dump *dump, struct vk_device *device)
{
   hash_table_foreach (&dump->accel_structs, entry)
      vk_destroy_rra_accel_struct_data(entry->data, device);

   _mesa_hash_table_fini(&dump->accel_structs, NULL);
   _mesa_hash_table_fini(&dump->referenced_buffers, NULL);
}

void
vk_acceleration_structure_dump_free_dead(struct vk_acceleration_structure_dump *dump, struct vk_device *device)
{
   hash_table_foreach (&dump->accel_structs, entry) {
      struct vk_acceleration_structure_dump_entry *data = entry->data;
      if (!data->is_dead)
         continue;

      vk_destroy_rra_accel_struct_data(data, device);
      _mesa_hash_table_remove(&dump->accel_structs, entry);
   }
}

void
vk_acceleration_structure_dump_handle_create_command_buffer(struct vk_acceleration_structure_dump *dump, struct vk_command_buffer *command_buffer)
{
   _mesa_hash_table_insert(&dump->referenced_buffers, command_buffer, _mesa_pointer_set_create(NULL));
}

void
vk_acceleration_structure_dump_handle_destroy_command_buffer(struct vk_acceleration_structure_dump *dump, struct vk_command_buffer *command_buffer)
{
   struct hash_entry *referenced_buffers_entry = _mesa_hash_table_search(&dump->referenced_buffers, command_buffer);
   struct set *referenced_buffers = referenced_buffers_entry->data;
   set_foreach_remove (referenced_buffers, entry)
      vk_ref_counted_buffer_unref((void *)entry->key, command_buffer->base.device);
   _mesa_set_destroy(referenced_buffers, NULL);
   _mesa_hash_table_remove(&dump->referenced_buffers, referenced_buffers_entry);
}

void
vk_acceleration_structure_dump_handle_reset_command_buffer(struct vk_acceleration_structure_dump *dump, struct vk_command_buffer *command_buffer)
{
   struct set *referenced_buffers = _mesa_hash_table_search(&dump->referenced_buffers, command_buffer)->data;
   set_foreach_remove (referenced_buffers, entry)
      vk_ref_counted_buffer_unref((void *)entry->key, command_buffer->base.device);
}

static void
handle_accel_struct_write(struct vk_acceleration_structure_dump *dump, struct vk_command_buffer *command_buffer, struct vk_acceleration_structure *accel_struct,
                          uint64_t size, bool can_be_tlas)
{
   size = MIN2(size, accel_struct->size);

   VkCommandBuffer _command_buffer = vk_command_buffer_to_handle(command_buffer);
   struct vk_device *device = command_buffer->base.device;

   struct hash_entry *entry = _mesa_hash_table_search(&dump->accel_structs, accel_struct);
   struct vk_acceleration_structure_dump_entry *data = entry->data;

   VkMemoryBarrier2 barrier = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
      .srcAccessMask = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
      .dstStageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
      .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT,
   };

   VkDependencyInfo dependency_info = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .memoryBarrierCount = 1,
      .pMemoryBarriers = &barrier,
   };

   device->dispatch_table.CmdPipelineBarrier2(_command_buffer, &dependency_info);

   barrier = (VkMemoryBarrier2){
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
      .dstStageMask = VK_PIPELINE_STAGE_2_NONE,
   };

   device->dispatch_table.CmdSetEvent2(_command_buffer, data->build_event, &dependency_info);

   if (!data->address)
      data->address = vk_acceleration_structure_get_va(accel_struct);

   if (data->size < size) {
      data->size = size;

      if (data->buffer)
         vk_ref_counted_buffer_unref(data->buffer, device);

      data->buffer = calloc(1, sizeof(struct vk_ref_counted_buffer));
      if (vk_ref_counted_buffer_init(data->buffer, device, size) != VK_SUCCESS)
         return;
   }

   data->can_be_tlas |= can_be_tlas;

   if (!data->buffer)
      return;

   struct set *referenced_buffers = _mesa_hash_table_search(&dump->referenced_buffers, command_buffer)->data;
   if (!_mesa_set_search(referenced_buffers, data->buffer)) {
      vk_ref_counted_buffer_ref(data->buffer);
      _mesa_set_add(referenced_buffers, data->buffer);
   }

   VkDeviceMemoryCopyKHR copy = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_MEMORY_COPY_KHR,
      .srcRange =
         {
            .address = vk_acceleration_structure_get_va(accel_struct),
            .size = size,
         },
      .dstRange =
         {
            .address = data->buffer->address,
            .size = size,
         },
   };

   VkCopyDeviceMemoryInfoKHR copy_info = {
      .sType = VK_STRUCTURE_TYPE_COPY_DEVICE_MEMORY_INFO_KHR,
      .regionCount = 1,
      .pRegions = &copy,
   };

   device->dispatch_table.CmdCopyMemoryKHR(_command_buffer, &copy_info);
}

void
vk_acceleration_structure_dump_handle_build(struct vk_acceleration_structure_dump *dump,
                                            struct vk_command_buffer *command_buffer,
                                            const VkAccelerationStructureBuildGeometryInfoKHR *build_infos,
                                            uint32_t build_count,
                                            const VkAccelerationStructureBuildRangeInfoKHR* const* build_range_infos)
{
   simple_mtx_lock(&dump->lock);

   for (uint32_t i = 0; i < build_count; ++i) {
      uint32_t *primitive_counts = alloca(build_infos[i].geometryCount * sizeof(uint32_t));
      for (uint32_t geometry_index = 0; geometry_index < build_infos[i].geometryCount; geometry_index++)
         primitive_counts[geometry_index] = build_range_infos[i][geometry_index].primitiveCount;

      /* vkd3d-proton specifies the size of the backing buffer. This can cause false positives when removing aliasing
       * acceleration structures, because a buffer can be used by multiple acceleration structures. Therefore we need to
       * compute the actual size. */
      VkAccelerationStructureBuildSizesInfoKHR size_info;
      command_buffer->base.device->dispatch_table.GetAccelerationStructureBuildSizesKHR(vk_device_to_handle(command_buffer->base.device),
                                                                       VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                                                       build_infos + i, primitive_counts, &size_info);

      VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, build_infos[i].dstAccelerationStructure);
      handle_accel_struct_write(dump, command_buffer, accel_struct, size_info.accelerationStructureSize,
                                build_infos[i].type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR);
   }

   simple_mtx_unlock(&dump->lock);
}

void
vk_acceleration_structure_dump_handle_copy(struct vk_acceleration_structure_dump *dump,
                                           struct vk_command_buffer *command_buffer,
                                           const VkCopyAccelerationStructureInfoKHR *info)
{
   simple_mtx_lock(&dump->lock);

   VK_FROM_HANDLE(vk_acceleration_structure, src, info->src);
   VK_FROM_HANDLE(vk_acceleration_structure, dst, info->dst);

   struct hash_entry *entry = _mesa_hash_table_search(&dump->accel_structs, src);
   struct vk_acceleration_structure_dump_entry *data = entry->data;
   handle_accel_struct_write(dump, command_buffer, dst, data->size, data->can_be_tlas);

   simple_mtx_unlock(&dump->lock);
}

void
vk_acceleration_structure_dump_handle_deserialize(struct vk_acceleration_structure_dump *dump,
                                                  struct vk_command_buffer *command_buffer,
                                                  const VkCopyMemoryToAccelerationStructureInfoKHR *info)
{
   simple_mtx_lock(&dump->lock);

   VK_FROM_HANDLE(vk_acceleration_structure, dst, info->dst);
   handle_accel_struct_write(dump, command_buffer, dst, dst->size, true);

   simple_mtx_unlock(&dump->lock);
}

VkResult
vk_acceleration_structure_dump_handle_create(struct vk_acceleration_structure_dump *dump, VkDevice _device,
                                             VkDeviceAddress address, VkAccelerationStructureTypeKHR type,
                                             VkAccelerationStructureKHR accel_struct)
{
   VK_FROM_HANDLE(vk_device, device, _device);

   struct vk_acceleration_structure_dump_entry *data = calloc(1, sizeof(struct vk_acceleration_structure_dump_entry));
   if (!data)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   VkResult result = VK_SUCCESS;

   data->address = address;
   data->type = type;
   data->is_dead = false;

   VkEventCreateInfo event_info = {
      .sType = VK_STRUCTURE_TYPE_EVENT_CREATE_INFO,
   };

   result = device->dispatch_table.CreateEvent(vk_device_to_handle(device), &event_info, NULL, &data->build_event);
   if (result != VK_SUCCESS) {
      free(data);
      return result;
   }

   simple_mtx_lock(&dump->lock);
   _mesa_hash_table_insert(&dump->accel_structs, accel_struct, data);
   simple_mtx_unlock(&dump->lock);

   return result;
}

void
vk_acceleration_structure_dump_handle_destroy(struct vk_acceleration_structure_dump *dump,
                                              VkAccelerationStructureKHR _accel_struct)
{
   if (!_accel_struct)
      return;

   simple_mtx_lock(&dump->lock);

   VK_FROM_HANDLE(vk_acceleration_structure, accel_struct, _accel_struct);
   struct hash_entry *entry = _mesa_hash_table_search(&dump->accel_structs, accel_struct);

   assert(entry);
   struct vk_acceleration_structure_dump_entry *data = entry->data;

   data->is_dead = true;

   simple_mtx_unlock(&dump->lock);
}
