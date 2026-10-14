/*
 * Copyright © 2022 Natalie Vock
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef VK_ACCELERATION_STRUCTURE_DUMP_H
#define VK_ACCELERATION_STRUCTURE_DUMP_H

#include "vulkan/vulkan_core.h"

#include "util/hash_table.h"
#include "util/simple_mtx.h"

#ifdef __cplusplus
extern "C" {
#endif

struct vk_ref_counted_buffer {
   VkDeviceMemory memory;
   VkBuffer buffer;
   VkDeviceAddress address;
   uint32_t ref_cnt;
};

struct vk_acceleration_structure_dump_entry {
   struct vk_ref_counted_buffer *buffer;
   VkEvent build_event;
   VkAccelerationStructureTypeKHR type;
   bool is_dead;
   bool can_be_tlas;
   uint64_t address;
   uint64_t size;
};

struct vk_acceleration_structure_dump {
   simple_mtx_t lock;
   struct hash_table accel_structs;
   struct hash_table referenced_buffers;
};

struct vk_device;
struct vk_command_buffer;

void vk_acceleration_structure_dump_init(struct vk_acceleration_structure_dump *dump);

void vk_acceleration_structure_dump_finish(struct vk_acceleration_structure_dump *dump, struct vk_device *device);

void vk_acceleration_structure_dump_free_dead(struct vk_acceleration_structure_dump *dump, struct vk_device *device);

void vk_acceleration_structure_dump_handle_create_command_buffer(struct vk_acceleration_structure_dump *dump,
                                                                 struct vk_command_buffer *command_buffer);

void vk_acceleration_structure_dump_handle_destroy_command_buffer(struct vk_acceleration_structure_dump *dump,
                                                                  struct vk_command_buffer *command_buffer);

void vk_acceleration_structure_dump_handle_reset_command_buffer(struct vk_acceleration_structure_dump *dump,
                                                                struct vk_command_buffer *command_buffer);

void vk_acceleration_structure_dump_handle_build(struct vk_acceleration_structure_dump *dump,
                                                 struct vk_command_buffer *command_buffer,
                                                 const VkAccelerationStructureBuildGeometryInfoKHR *build_infos,
                                                 uint32_t build_count,
                                                 const VkAccelerationStructureBuildRangeInfoKHR* const* build_range_infos);

void vk_acceleration_structure_dump_handle_copy(struct vk_acceleration_structure_dump *dump,
                                                struct vk_command_buffer *command_buffer,
                                                const VkCopyAccelerationStructureInfoKHR *info);

void vk_acceleration_structure_dump_handle_deserialize(struct vk_acceleration_structure_dump *dump,
                                                       struct vk_command_buffer *command_buffer,
                                                       const VkCopyMemoryToAccelerationStructureInfoKHR *info);

VkResult vk_acceleration_structure_dump_handle_create(struct vk_acceleration_structure_dump *dump, VkDevice _device,
                                                      VkDeviceAddress address, VkAccelerationStructureTypeKHR type,
                                                      VkAccelerationStructureKHR accel_struct);

void vk_acceleration_structure_dump_handle_destroy(struct vk_acceleration_structure_dump *dump,
                                                   VkAccelerationStructureKHR accel_struct);

#ifdef __cplusplus
}
#endif

#endif
