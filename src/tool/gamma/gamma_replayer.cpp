/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */
#include "gamma_replayer.h"
#include "radv/gamma_stats_radv.h"
#include "shaders/gamma_shader_interface.h"
#include "util/u_math.h"
#include "vulkan/vulkan_core.h"

static const uint32_t rgen_spirv[] = {
#include "shaders/trace_rays_rgen.spv.h"
};

static const uint32_t ahit_spirv[] = {
#include "shaders/trace_rays_rahit.spv.h"
};

static const uint32_t isec_spirv[] = {
#include "shaders/trace_rays_rint.spv.h"
};

static const uint32_t chit_spirv[] = {
#include "shaders/trace_rays_rchit.spv.h"
};

static const uint32_t miss_spirv[] = {
#include "shaders/trace_rays_rmiss.spv.h"
};

#include <cinttypes>

gamma_acceleration_structure_build::gamma_acceleration_structure_build(gamma_replayer *replayer): replayer(replayer)
{
}

void
gamma_acceleration_structure_build::load(char *chunk_data, uint32_t chunk_size)
{
   gamma_acceleration_structure_build_info_header *header =
      (gamma_acceleration_structure_build_info_header *)chunk_data;
   char *geom_data = chunk_data + sizeof(gamma_acceleration_structure_build_info_header);

   range_infos.resize(header->geometry_count);
   geom_infos.resize(header->geometry_count);

   prim_data_size = 0;
   total_prim_count = 0;
   char *geom_iter = geom_data;
   for (uint32_t i = 0; i < header->geometry_count; ++i) {
      geom_infos[i].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
      geom_infos[i].geometryType = header->geometry_type;

      gamma_acceleration_structure_geometry_info *geom = (gamma_acceleration_structure_geometry_info *)geom_iter;
      geom_infos[i].flags = geom->geometry_flags;
      range_infos[i] = {
         .primitiveCount = geom->primitive_count,
      };

      geom_iter += sizeof(gamma_acceleration_structure_geometry_info);
      switch (header->geometry_type) {
      case VK_GEOMETRY_TYPE_TRIANGLES_KHR:
         geom_infos[i].geometry.triangles = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
            .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
            .vertexData = {.deviceAddress = prim_data_size},
            .vertexStride = 3 * sizeof(float),
            .maxVertex = geom->primitive_count * 3,
            .indexType = VK_INDEX_TYPE_NONE_KHR,
         };
         geom_iter += geom->primitive_count * sizeof(gamma_acceleration_structure_triangle_primitive);
         prim_data_size += geom->primitive_count * 9 * sizeof(float);
         break;
      case VK_GEOMETRY_TYPE_AABBS_KHR:
         geom_infos[i].geometry.aabbs = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR,
            .data = {.deviceAddress = prim_data_size},
            .stride = 6 * sizeof(float),
         };
         geom_iter += geom->primitive_count * sizeof(gamma_acceleration_structure_aabb_primitive);
         prim_data_size += geom->primitive_count * 6 * sizeof(float);
         break;
      case VK_GEOMETRY_TYPE_INSTANCES_KHR:
         geom_infos[i].geometry.instances = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
            .data = {.deviceAddress = prim_data_size},
         };
         geom_iter += geom->primitive_count * sizeof(VkAccelerationStructureInstanceKHR);
         prim_data_size += geom->primitive_count * sizeof(VkAccelerationStructureInstanceKHR);
         break;
      default:
         assert(!"gamma: Unhandled geometry type!\n");
      }

      total_prim_count += geom->primitive_count;
   }

   build_info = {
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
      .pNext = nullptr,
      .type = header->geometry_type == VK_GEOMETRY_TYPE_INSTANCES_KHR ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR
                                                                      : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
      .flags = header->build_flags,
      .geometryCount = header->geometry_count,
      .pGeometries = geom_infos.data(),
   };

   prim_data_buffer = gamma_create_backed_buffer(
      (struct gamma_device *)replayer, MAX2(prim_data_size, 1), gamma_memory_type_device_local,
      VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
         VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
      false);

   std::vector<uint32_t> prim_counts;
   for (auto &range_info : range_infos)
      prim_counts.push_back(range_info.primitiveCount);

   VkAccelerationStructureBuildSizesInfoKHR size_info = {
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR,
   };
   replayer->vkGetAccelerationStructureBuildSizesKHR(replayer->device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                                     &build_info, prim_counts.data(), &size_info);

   as_storage = gamma_create_backed_buffer(
      (struct gamma_device *)replayer, size_info.accelerationStructureSize, gamma_memory_type_device_local,
      VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
         VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
      false);
   build_scratch = gamma_create_backed_buffer(
      (struct gamma_device *)replayer, size_info.buildScratchSize, gamma_memory_type_device_local,
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);

   VkAccelerationStructureCreateInfoKHR as_info = {
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
      .buffer = as_storage->buffer,
      .size = size_info.accelerationStructureSize,
      .type = build_info.type,
   };
   gamma_check_vk_result(replayer->vkCreateAccelerationStructureKHR(replayer->device, &as_info, NULL, &structure));
   build_info.dstAccelerationStructure = structure;
   build_info.scratchData.deviceAddress = build_scratch->address;

   for (auto &info : geom_infos) {
      switch (info.geometryType) {
      case VK_GEOMETRY_TYPE_TRIANGLES_KHR:
         info.geometry.triangles.vertexData.deviceAddress += prim_data_buffer->address;
         break;
      case VK_GEOMETRY_TYPE_AABBS_KHR:
         info.geometry.aabbs.data.deviceAddress += prim_data_buffer->address;
         break;
      case VK_GEOMETRY_TYPE_INSTANCES_KHR:
         info.geometry.instances.data.deviceAddress += prim_data_buffer->address;
         break;
      default:
         assert(!"Unhandled geometry type!");
         break;
      }
   }
   build_info.pGeometries = geom_infos.data();

   if (prim_data_size == 0)
      return;

   if (build_info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR)
      prim_data = replayer->upload_memory(prim_data_buffer);
   else
      prim_data = malloc(prim_data_size);

   geom_iter = geom_data;
   prim_data_size = 0;
   for (uint32_t i = 0; i < header->geometry_count; ++i) {
      gamma_acceleration_structure_geometry_info *geom = (gamma_acceleration_structure_geometry_info *)geom_iter;
      geom_iter += sizeof(gamma_acceleration_structure_geometry_info);
      void *src_prim_data = geom_iter;
      size_t prim_size = geom->primitive_count;

      switch (header->geometry_type) {
      case VK_GEOMETRY_TYPE_TRIANGLES_KHR:
         prim_size *= sizeof(gamma_acceleration_structure_triangle_primitive);
         break;
      case VK_GEOMETRY_TYPE_AABBS_KHR:
         prim_size *= sizeof(gamma_acceleration_structure_aabb_primitive);
         break;
      case VK_GEOMETRY_TYPE_INSTANCES_KHR:
         prim_size *= sizeof(VkAccelerationStructureInstanceKHR);
         break;
      default:
         assert(!"gamma: Unhandled geometry type!\n");
      }
      memcpy((char *)prim_data + prim_data_size, src_prim_data, prim_size);
      geom_iter += prim_size;
      prim_data_size += prim_size;
   }
}

gamma_trace_rays::gamma_trace_rays(gamma_replayer *replayer): replayer(replayer)
{
}

void
gamma_trace_rays::load(const char *chunk_data, uint32_t chunk_size)
{
   memcpy(&info_header, chunk_data, sizeof(info_header));
   chunk_data += sizeof(info_header);

   base_indices = gamma_create_backed_buffer(
      replayer, info_header.invocation_count * 2 * sizeof(uint32_t), gamma_memory_type_device_local,
      VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
   uint32_t *base_indices_upload = (uint32_t *)replayer->upload_memory(base_indices);

   const char *data = chunk_data;
   uint32_t base_index = 0;
   for (uint32_t i = 0; i < info_header.invocation_count; i++) {
      const gamma_trace_rays_invocation_info_header *invocartion_info =
         (const gamma_trace_rays_invocation_info_header *)data;

      base_indices_upload[i * 2 + 0] = base_index;
      base_indices_upload[i * 2 + 1] = invocartion_info->ray_count;

      base_index += invocartion_info->ray_count;
      data +=
         sizeof(gamma_trace_rays_invocation_info_header) + invocartion_info->ray_count * sizeof(gamma_trace_ray_info);
   }

   if (!base_index)
      return;

   trace_ray_infos = gamma_create_backed_buffer(
      replayer, base_index * sizeof(gamma_trace_ray_shader_info), gamma_memory_type_device_local,
      VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
   gamma_trace_ray_shader_info *trace_ray_infos_upload =
      (gamma_trace_ray_shader_info *)replayer->upload_memory(trace_ray_infos);

   data = chunk_data;
   base_index = 0;
   for (uint32_t i = 0; i < info_header.invocation_count; i++) {
      const gamma_trace_rays_invocation_info_header *invocartion_info =
         (const gamma_trace_rays_invocation_info_header *)data;
      data += sizeof(gamma_trace_rays_invocation_info_header);
      for (uint32_t j = 0; j < invocartion_info->ray_count; j++) {
         const gamma_trace_ray_info *trace_ray_info = (const gamma_trace_ray_info *)data;
         data += sizeof(gamma_trace_ray_info);

         trace_ray_infos_upload[base_index].accel_struct =
            replayer->builds[trace_ray_info->accel_struct]->as_storage->address;
         trace_ray_infos_upload[base_index].origin = {trace_ray_info->origin[0], trace_ray_info->origin[1],
                                                      trace_ray_info->origin[2]};
         trace_ray_infos_upload[base_index].tmin = trace_ray_info->tmin;
         trace_ray_infos_upload[base_index].direction = {trace_ray_info->direction[0], trace_ray_info->direction[1],
                                                         trace_ray_info->direction[2]};
         trace_ray_infos_upload[base_index].tmax = trace_ray_info->tmax;
         trace_ray_infos_upload[base_index].flags_cull_mask = trace_ray_info->flags | (trace_ray_info->cull_mask << 16);
         trace_ray_infos_upload[base_index].t = trace_ray_info->t;

         base_index++;
      }
   }
}

void
gamma_replayer::print_results(const char *dst_name, FILE *dst)
{
   fprintf(dst, "Filename,Run,ASIndex,PrimCount,BuildTime,CompactedSize");
   if (!results.empty()) {
      for (const auto &stat : results[0].driver_stats)
         fprintf(dst, ",%s", stat.first.c_str());
   }
   fprintf(dst, "\n");

   for (uint32_t i = 0; i < results.size(); i++) {
      const BenchmarkResult &result = results[i];
      for (uint32_t run = 0; run < result.build_times.size(); run++) {
         fprintf(dst, "%s,%u,%u,%u,%" PRIu64 ",%" PRIu64, dst_name, run, i, builds[i]->total_prim_count,
                 result.build_times[run], result.compacted_size);
         for (const auto &stat : result.driver_stats)
            fprintf(dst, ",%f", stat.second);
         fprintf(dst, "\n");
      }
   }
}

static bool
replay_pdev_supported(VkInstance instance, VkPhysicalDevice pdev)
{
   VkPhysicalDeviceRayTracingPipelineFeaturesKHR ray_tracing_pipeline_features = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR,
   };

   VkPhysicalDeviceAccelerationStructureFeaturesKHR as_features = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
      .pNext = &ray_tracing_pipeline_features,
   };

   VkPhysicalDeviceVulkan12Features features12 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
      .pNext = &as_features,
   };

   VkPhysicalDeviceFeatures2 features2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
      .pNext = &features12,
   };
   vkGetPhysicalDeviceFeatures2(pdev, &features2);

   if (!as_features.accelerationStructure || !features12.hostQueryReset || !features12.scalarBlockLayout ||
       !features2.features.shaderInt64 || !ray_tracing_pipeline_features.rayTracingPipeline)
      return false;
   return true;
}

int
gamma_replayer_init(gamma_replayer *replayer)
{
   const char *device_exts[] = {
      VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
      VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
      VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME,
   };

   VkPhysicalDeviceRayTracingPipelineFeaturesKHR ray_tracing_pipeline_features = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR,
      .rayTracingPipeline = true,
   };

   VkPhysicalDeviceAccelerationStructureFeaturesKHR accel_struct_features = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
      .pNext = &ray_tracing_pipeline_features,
      .accelerationStructure = true,
   };

   VkPhysicalDeviceVulkan12Features vk12Features = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
      .pNext = &accel_struct_features,
      .scalarBlockLayout = true,
      .hostQueryReset = true,
      .bufferDeviceAddress = true,
   };

   VkPhysicalDeviceFeatures2 features2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
      .pNext = &vk12Features,
      .features =
         {
            .shaderInt64 = true,
         },
   };

   if (gamma_device_init(replayer, replay_pdev_supported, 0, nullptr, ARRAY_SIZE(device_exts), device_exts, nullptr,
                         &features2)) {
      fprintf(stderr, "gamma: Failed to initialize base Vulkan structures\n");
      return 1;
   }

   VkPhysicalDeviceRayTracingPipelinePropertiesKHR ray_tracing_pipeline_properties = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_PROPERTIES_KHR,
   };
   VkPhysicalDeviceVulkan12Properties vulkan12_properties = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES,
      .pNext = &ray_tracing_pipeline_properties,
   };
   VkPhysicalDeviceProperties2 properties2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
      .pNext = &vulkan12_properties,
   };
   vkGetPhysicalDeviceProperties2(replayer->pdev, &properties2);
   replayer->driver = vulkan12_properties.driverID;
   replayer->timestamp_period = properties2.properties.limits.timestampPeriod;

   VkCommandPoolCreateInfo command_pool_info = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
      .queueFamilyIndex = replayer->queue_family_index,
   };
   gamma_check_vk_result(vkCreateCommandPool(replayer->device, &command_pool_info, NULL, &replayer->command_pool));
   VkCommandBufferAllocateInfo cmdbuf_alloc_info = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = replayer->command_pool,
      .commandBufferCount = 1,
   };
   gamma_check_vk_result(vkAllocateCommandBuffers(replayer->device, &cmdbuf_alloc_info, &replayer->command_buffer));

   PFN_vkCreateRayTracingPipelinesKHR vkCreateRayTracingPipelinesKHR =
      (PFN_vkCreateRayTracingPipelinesKHR)vkGetDeviceProcAddr(replayer->device, "vkCreateRayTracingPipelinesKHR");
   PFN_vkGetRayTracingShaderGroupHandlesKHR vkGetRayTracingShaderGroupHandlesKHR =
      (PFN_vkGetRayTracingShaderGroupHandlesKHR)vkGetDeviceProcAddr(replayer->device,
                                                                    "vkGetRayTracingShaderGroupHandlesKHR");
   replayer->vkCmdTraceRaysKHR = (PFN_vkCmdTraceRaysKHR)vkGetDeviceProcAddr(replayer->device, "vkCmdTraceRaysKHR");

   replayer->vkCreateAccelerationStructureKHR =
      (PFN_vkCreateAccelerationStructureKHR)vkGetDeviceProcAddr(replayer->device, "vkCreateAccelerationStructureKHR");
   replayer->vkDestroyAccelerationStructureKHR =
      (PFN_vkDestroyAccelerationStructureKHR)vkGetDeviceProcAddr(replayer->device, "vkDestroyAccelerationStructureKHR");
   replayer->vkGetAccelerationStructureBuildSizesKHR = (PFN_vkGetAccelerationStructureBuildSizesKHR)vkGetDeviceProcAddr(
      replayer->device, "vkGetAccelerationStructureBuildSizesKHR");
   replayer->vkCmdBuildAccelerationStructuresKHR = (PFN_vkCmdBuildAccelerationStructuresKHR)vkGetDeviceProcAddr(
      replayer->device, "vkCmdBuildAccelerationStructuresKHR");
   replayer->vkCmdWriteAccelerationStructuresPropertiesKHR =
      (PFN_vkCmdWriteAccelerationStructuresPropertiesKHR)vkGetDeviceProcAddr(
         replayer->device, "vkCmdWriteAccelerationStructuresPropertiesKHR");

   VkPushConstantRange push_constant_range = {
      .stageFlags = VK_SHADER_STAGE_RAYGEN_BIT_KHR | VK_SHADER_STAGE_ANY_HIT_BIT_KHR |
                    VK_SHADER_STAGE_INTERSECTION_BIT_KHR | VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR |
                    VK_SHADER_STAGE_MISS_BIT_KHR,
      .size = sizeof(gamma_trace_rays_push_constants),
   };

   VkPipelineLayoutCreateInfo layout_create_info = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &push_constant_range,
   };
   gamma_check_vk_result(
      vkCreatePipelineLayout(replayer->device, &layout_create_info, nullptr, &replayer->pipeline_layout));

   VkShaderModule rgen_module, ahit_module, isec_module, chit_module, miss_module;

   VkShaderModuleCreateInfo rgen_module_create_info = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(rgen_spirv),
      .pCode = rgen_spirv,
   };
   gamma_check_vk_result(vkCreateShaderModule(replayer->device, &rgen_module_create_info, nullptr, &rgen_module));

   VkShaderModuleCreateInfo ahit_create_info = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(ahit_spirv),
      .pCode = ahit_spirv,
   };
   gamma_check_vk_result(vkCreateShaderModule(replayer->device, &ahit_create_info, nullptr, &ahit_module));

   VkShaderModuleCreateInfo isec_create_info = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(isec_spirv),
      .pCode = isec_spirv,
   };
   gamma_check_vk_result(vkCreateShaderModule(replayer->device, &isec_create_info, nullptr, &isec_module));

   VkShaderModuleCreateInfo chit_create_info = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(chit_spirv),
      .pCode = chit_spirv,
   };
   gamma_check_vk_result(vkCreateShaderModule(replayer->device, &chit_create_info, nullptr, &chit_module));

   VkShaderModuleCreateInfo miss_create_info = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(miss_spirv),
      .pCode = miss_spirv,
   };
   gamma_check_vk_result(vkCreateShaderModule(replayer->device, &miss_create_info, nullptr, &miss_module));

   VkPipelineShaderStageCreateInfo stage_create_infos[] = {
      {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_RAYGEN_BIT_KHR,
         .module = rgen_module,
         .pName = "main",
      },
      {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_ANY_HIT_BIT_KHR,
         .module = ahit_module,
         .pName = "main",
      },
      {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_INTERSECTION_BIT_KHR,
         .module = isec_module,
         .pName = "main",
      },
      {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR,
         .module = chit_module,
         .pName = "main",
      },
      {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_MISS_BIT_KHR,
         .module = miss_module,
         .pName = "main",
      },
   };

   VkRayTracingShaderGroupCreateInfoKHR group_create_infos[] = {
      {
         .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
         .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR,
         .generalShader = 0, /* rgen */
         .closestHitShader = VK_SHADER_UNUSED_KHR,
         .anyHitShader = VK_SHADER_UNUSED_KHR,
         .intersectionShader = VK_SHADER_UNUSED_KHR,
      },
      {
         .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
         .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR,
         .generalShader = 4, /* miss */
         .closestHitShader = VK_SHADER_UNUSED_KHR,
         .anyHitShader = VK_SHADER_UNUSED_KHR,
         .intersectionShader = VK_SHADER_UNUSED_KHR,
      },
      {
         .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
         .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR,
         .generalShader = VK_SHADER_UNUSED_KHR,
         .closestHitShader = 3,
         .anyHitShader = 1,
         .intersectionShader = VK_SHADER_UNUSED_KHR,
      },
      {
         .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
         .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR,
         .generalShader = VK_SHADER_UNUSED_KHR,
         .closestHitShader = 3,
         .anyHitShader = VK_SHADER_UNUSED_KHR,
         .intersectionShader = 2,
      },
   };

   VkRayTracingPipelineCreateInfoKHR pipeline_create_info = {
      .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR,
      .stageCount = ARRAY_SIZE(stage_create_infos),
      .pStages = stage_create_infos,
      .groupCount = ARRAY_SIZE(group_create_infos),
      .pGroups = group_create_infos,
      .maxPipelineRayRecursionDepth = 1,
      .layout = replayer->pipeline_layout,
   };

   gamma_check_vk_result(vkCreateRayTracingPipelinesKHR(replayer->device, VK_NULL_HANDLE, VK_NULL_HANDLE, 1,
                                                        &pipeline_create_info, nullptr, &replayer->pipeline));

   uint32_t shader_group_stride = align(ray_tracing_pipeline_properties.shaderGroupHandleSize,
                                        ray_tracing_pipeline_properties.shaderGroupHandleAlignment);
   uint32_t sbt_size = 0;
   /* rgen SBT */
   sbt_size += shader_group_stride;
   sbt_size = align(sbt_size, ray_tracing_pipeline_properties.shaderGroupBaseAlignment);
   /* miss SBT */
   uint32_t miss_sbt_offset = sbt_size;
   sbt_size += shader_group_stride;
   sbt_size = align(sbt_size, ray_tracing_pipeline_properties.shaderGroupBaseAlignment);
   /* hit SBT */
   uint32_t hit_sbt_offset = sbt_size;
   sbt_size += shader_group_stride * 2;

   void *shader_group_handles =
      malloc(ARRAY_SIZE(group_create_infos) * ray_tracing_pipeline_properties.shaderGroupHandleSize);

   gamma_check_vk_result(vkGetRayTracingShaderGroupHandlesKHR(
      replayer->device, replayer->pipeline, 0, ARRAY_SIZE(group_create_infos),
      ARRAY_SIZE(group_create_infos) * ray_tracing_pipeline_properties.shaderGroupHandleSize, shader_group_handles));

   replayer->sbt =
      gamma_create_backed_buffer(replayer, sbt_size, gamma_memory_type_device_local,
                                 VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT |
                                    VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR,
                                 false);

   char *sbt_map = (char *)replayer->upload_memory(replayer->sbt);

   char *dst_sbt = sbt_map;
   char *src_sbt = (char *)shader_group_handles;

   /* copy rgen SBT */
   memcpy(dst_sbt, src_sbt, ray_tracing_pipeline_properties.shaderGroupHandleSize);
   src_sbt += ray_tracing_pipeline_properties.shaderGroupHandleSize;

   /* copy miss SBT */
   dst_sbt = sbt_map + miss_sbt_offset;
   memcpy(dst_sbt, src_sbt, ray_tracing_pipeline_properties.shaderGroupHandleSize);
   src_sbt += ray_tracing_pipeline_properties.shaderGroupHandleSize;

   /* copy hit SBT */
   dst_sbt = sbt_map + hit_sbt_offset;
   memcpy(dst_sbt, src_sbt, ray_tracing_pipeline_properties.shaderGroupHandleSize);
   src_sbt += ray_tracing_pipeline_properties.shaderGroupHandleSize;
   dst_sbt += shader_group_stride;
   memcpy(dst_sbt, src_sbt, ray_tracing_pipeline_properties.shaderGroupHandleSize);

   replayer->rgen_sbt = {
      .deviceAddress = replayer->sbt->address,
      .stride = ray_tracing_pipeline_properties.shaderGroupHandleSize,
      .size = ray_tracing_pipeline_properties.shaderGroupHandleSize,
   };
   replayer->miss_sbt = {
      .deviceAddress = replayer->sbt->address + miss_sbt_offset,
      .stride = shader_group_stride,
      .size = ray_tracing_pipeline_properties.shaderGroupHandleSize,
   };
   replayer->hit_sbt = {
      .deviceAddress = replayer->sbt->address + hit_sbt_offset,
      .stride = shader_group_stride,
      .size = shader_group_stride + ray_tracing_pipeline_properties.shaderGroupHandleSize,
   };

   return 0;
}

void
gamma_replayer_destroy(gamma_replayer *replayer)
{
   for (auto &build : replayer->builds)
      replayer->destroy_build(build.get());
   vkFreeCommandBuffers(replayer->device, replayer->command_pool, 1, &replayer->command_buffer);
   vkDestroyCommandPool(replayer->device, replayer->command_pool, NULL);
   vkDestroyQueryPool(replayer->device, replayer->time_query_pool, NULL);
}

void
gamma_replayer::load(FILE *file)
{
   gamma_header header;
   fread(&header, sizeof(header), 1, file);
   for (uint32_t i = 0; i < header.chunk_count; i++) {
      gamma_chunk_header chunk_header;
      fread(&chunk_header, sizeof(chunk_header), 1, file);

      if (chunk_header.type == gamma_chunk_type_acceleration_structure ||
          (chunk_header.type & GAMMA_CHUNK_TYPE_DRIVER_BIT)) {
         continue;
      } else if (chunk_header.type == gamma_chunk_type_build_info) {
         std::unique_ptr<gamma_acceleration_structure_build> build =
            std::make_unique<gamma_acceleration_structure_build>(this);
         char *chunk_data = (char *)malloc(chunk_header.size);
         fread(chunk_data, 1, chunk_header.size, file);
         build->load(chunk_data, chunk_header.size);
         free(chunk_data);
         builds.push_back(std::move(build));
      } else if (chunk_header.type == gamma_chunk_type_trace_rays_info) {
         std::unique_ptr<gamma_trace_rays> trace = std::make_unique<gamma_trace_rays>(this);
         char *chunk_data = (char *)malloc(chunk_header.size);
         fread(chunk_data, 1, chunk_header.size, file);
         trace->load(chunk_data, chunk_header.size);
         free(chunk_data);
         traces.push_back(std::move(trace));
      } else {
         fprintf(stderr, "gamma: Invalid gamma_chunk_type\n");
         exit(1);
      }
   }

   for (auto &build : builds)
      populate(build.get());
   flush_upload_memory();

   time_query_count = builds.size() * 2;
   VkQueryPoolCreateInfo query_pool_info = {
      .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
      .queryType = VK_QUERY_TYPE_TIMESTAMP,
      .queryCount = time_query_count,
   };
   vkCreateQueryPool(device, &query_pool_info, NULL, &time_query_pool);

   size_query_count = builds.size();
   query_pool_info = {
      .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
      .queryType = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR,
      .queryCount = size_query_count,
   };
   vkCreateQueryPool(device, &query_pool_info, NULL, &size_query_pool);
}

void
gamma_replayer::populate(gamma_acceleration_structure_build *build)
{
   if (build->build_info.type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR) {
      void *prim_data_ptr = upload_memory(build->prim_data_buffer);
      for (size_t instance_offset = 0; instance_offset < build->prim_data_size;
           instance_offset += sizeof(VkAccelerationStructureInstanceKHR)) {
         VkAccelerationStructureInstanceKHR instance;
         memcpy(&instance, (char *)build->prim_data + instance_offset, sizeof(VkAccelerationStructureInstanceKHR));
         if (instance.accelerationStructureReference == UINT32_MAX)
            instance.accelerationStructureReference = 0;
         else
            instance.accelerationStructureReference =
               builds[instance.accelerationStructureReference]->as_storage->address;
         memcpy((char *)prim_data_ptr + instance_offset, &instance, sizeof(VkAccelerationStructureInstanceKHR));
      }
   }
}

void
gamma_replayer::build(gamma_acceleration_structure_build *build)
{
   VkAccelerationStructureBuildRangeInfoKHR *range = build->range_infos.data();
   this->vkCmdBuildAccelerationStructuresKHR(command_buffer, 1, &build->build_info, &range);
}

void
gamma_replayer::destroy_build(gamma_acceleration_structure_build *build)
{
   this->vkDestroyAccelerationStructureKHR(device, build->structure, 0);
}

void
gamma_replayer_run(gamma_replayer *replayer, uint32_t permutation_seed, uint32_t num_test_runs)
{
   replayer->results.clear();
   replayer->results.resize(replayer->builds.size());

   std::vector<gamma_acceleration_structure_build *> permuted_builds;
   std::vector<uint32_t> inv_permutation;
   permuted_builds.reserve(replayer->builds.size());
   inv_permutation.reserve(replayer->builds.size());
   if (permutation_seed) {
      srand(permutation_seed);
      for (size_t i = 0; i < replayer->builds.size(); ++i) {
         if (!i)
            permuted_builds.push_back(replayer->builds[0].get());

         auto build_insertion_point = permuted_builds.begin();
         auto permute_insertion_point = inv_permutation.begin();
         size_t insertion_index = rand() % permuted_builds.size();

         std::advance(build_insertion_point, insertion_index);
         std::advance(permute_insertion_point, insertion_index);

         permuted_builds.insert(build_insertion_point, replayer->builds[i].get());
         inv_permutation.insert(permute_insertion_point, i);
      }
   } else {
      size_t i = 0;
      for (auto &build : replayer->builds) {
         permuted_builds.push_back(build.get());
         inv_permutation.push_back(i++);
      }
   }

   for (uint32_t run = 0; run < num_test_runs; ++run) {
      bool has_driver_stats = replayer->driver == VK_DRIVER_ID_MESA_RADV && !run;

      vkResetQueryPool(replayer->device, replayer->time_query_pool, 0, replayer->time_query_count);
      vkResetQueryPool(replayer->device, replayer->size_query_pool, 0, replayer->size_query_count);
      gamma_check_vk_result(vkResetCommandPool(replayer->device, replayer->command_pool, 0));

      VkCommandBufferBeginInfo begin_info = {
         .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
         .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
      };
      VkSubmitInfo submitInfo = {
         .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
         .commandBufferCount = 1,
         .pCommandBuffers = &replayer->command_buffer,
      };

      gamma_check_vk_result(vkBeginCommandBuffer(replayer->command_buffer, &begin_info));

      /* Synchronize uploading the input data */
      if (!run) {
         VkMemoryBarrier barrier = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
         };
         vkCmdPipelineBarrier(replayer->command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                              VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &barrier, 0, nullptr, 0,
                              nullptr);
      }

      uint32_t timestamp_index = 0;
      size_t num_builds_pending = 0;
      for (bool blas = true;; blas = false) {
         for (unsigned i = 0; i < permuted_builds.size(); ++i) {
            auto build = permuted_builds[i];
            if ((build->build_info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR) != blas)
               continue;

            vkCmdWriteTimestamp(replayer->command_buffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, replayer->time_query_pool,
                                timestamp_index++);
            replayer->build(build);
            VkMemoryBarrier barrier = {
               .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
               .srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
               .dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR,
            };
            if (has_driver_stats)
               barrier.dstAccessMask |= VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(replayer->command_buffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
            vkCmdWriteTimestamp(replayer->command_buffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, replayer->time_query_pool,
                                timestamp_index++);

            if (!run) {
               replayer->vkCmdWriteAccelerationStructuresPropertiesKHR(
                  replayer->command_buffer, 1, &build->structure,
                  VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, replayer->size_query_pool, i);
            }

            if (++num_builds_pending > 400) {
               gamma_check_vk_result(vkEndCommandBuffer(replayer->command_buffer));
               gamma_check_vk_result(vkQueueSubmit(replayer->queue, 1, &submitInfo, VK_NULL_HANDLE));
               gamma_check_vk_result(vkDeviceWaitIdle(replayer->device));

               gamma_check_vk_result(vkResetCommandPool(replayer->device, replayer->command_pool, 0));
               gamma_check_vk_result(vkBeginCommandBuffer(replayer->command_buffer, &begin_info));

               num_builds_pending = 0;
            }
         }
         if (!blas)
            break;
      }

      gamma_check_vk_result(vkEndCommandBuffer(replayer->command_buffer));
      gamma_check_vk_result(vkQueueSubmit(replayer->queue, 1, &submitInfo, VK_NULL_HANDLE));
      gamma_check_vk_result(vkDeviceWaitIdle(replayer->device));

      assert(timestamp_index == replayer->time_query_count);

      std::vector<uint64_t> timestamps = std::vector<uint64_t>(replayer->time_query_count);
      std::vector<uint64_t> sizes = std::vector<uint64_t>(replayer->size_query_count);
      gamma_check_vk_result(vkGetQueryPoolResults(replayer->device, replayer->time_query_pool, 0,
                                                  replayer->time_query_count, timestamps.size() * sizeof(uint64_t),
                                                  timestamps.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT));
      if (!run) {
         gamma_check_vk_result(vkGetQueryPoolResults(replayer->device, replayer->size_query_pool, 0,
                                                     replayer->size_query_count, sizes.size() * sizeof(uint64_t),
                                                     sizes.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT));
      }

      std::shared_ptr<gamma_backed_buffer> accel_struct_download = nullptr;
      uint64_t max_size = 1;
      if (has_driver_stats) {
         if (!replayer->traces.empty()) {
            std::shared_ptr<gamma_backed_buffer> hashes = gamma_create_backed_buffer(
               replayer, replayer->traces.size() * sizeof(uint32_t), gamma_memory_type_host_visible_cached,
               VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true);

            gamma_check_vk_result(vkResetCommandPool(replayer->device, replayer->command_pool, 0));
            gamma_check_vk_result(vkBeginCommandBuffer(replayer->command_buffer, &begin_info));

            VkMemoryBarrier barrier = {
               .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
               .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
               .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            };
            vkCmdPipelineBarrier(replayer->command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_RAY_TRACING_SHADER_BIT_KHR, 0, 1, &barrier, 0, nullptr, 0, nullptr);

            vkCmdBindPipeline(replayer->command_buffer, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, replayer->pipeline);
            for (uint32_t i = 0; i < replayer->traces.size(); i++) {
               if (!replayer->traces[i]->trace_ray_infos)
                  continue;

               gamma_trace_rays_push_constants consts = {
                  .base_indices = replayer->traces[i]->base_indices->address,
                  .trace_infos = replayer->traces[i]->trace_ray_infos->address,
                  .hash_addr = hashes->address + i * sizeof(uint32_t),
               };
               vkCmdPushConstants(replayer->command_buffer, replayer->pipeline_layout,
                                  VK_SHADER_STAGE_RAYGEN_BIT_KHR | VK_SHADER_STAGE_ANY_HIT_BIT_KHR |
                                     VK_SHADER_STAGE_INTERSECTION_BIT_KHR | VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR |
                                     VK_SHADER_STAGE_MISS_BIT_KHR,
                                  0, sizeof(consts), &consts);

               replayer->vkCmdTraceRaysKHR(replayer->command_buffer, &replayer->rgen_sbt, &replayer->miss_sbt,
                                           &replayer->hit_sbt, &replayer->hit_sbt,
                                           replayer->traces[i]->info_header.invocation_count, 1, 1);
            }

            gamma_check_vk_result(vkEndCommandBuffer(replayer->command_buffer));
            gamma_check_vk_result(vkQueueSubmit(replayer->queue, 1, &submitInfo, VK_NULL_HANDLE));
            gamma_check_vk_result(vkDeviceWaitIdle(replayer->device));
         }

#define GAMMA_AS_DOWNLOAD_BATCH_SIZE 32

         for (uint64_t size : sizes)
            max_size = MAX2(max_size, size);

         accel_struct_download =
            gamma_create_backed_buffer(replayer, max_size * GAMMA_AS_DOWNLOAD_BATCH_SIZE,
                                       gamma_memory_type_host_visible_cached, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
      }

      timestamp_index = 0;
      /* iterate in the exact same order as timestamps were written */
      for (bool blas = true;; blas = false) {
         for (unsigned i = 0; i < permuted_builds.size(); ++i) {
            auto build = permuted_builds[i];
            if ((build->build_info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR) != blas)
               continue;

            uint64_t build_time =
               (timestamps[timestamp_index + 1] - timestamps[timestamp_index]) * replayer->timestamp_period;
            BenchmarkResult &result = replayer->results[inv_permutation[i]];
            result.build_times.push_back(build_time);
            if (!run)
               result.compacted_size = sizes[i];

            timestamp_index += 2;
         }
         if (!blas)
            break;
      }

      if (has_driver_stats) {
         uint32_t last_index = 0;

         gamma_check_vk_result(vkResetCommandPool(replayer->device, replayer->command_pool, 0));
         gamma_check_vk_result(vkBeginCommandBuffer(replayer->command_buffer, &begin_info));

         for (unsigned i = 0; i < permuted_builds.size(); ++i) {
            auto build = permuted_builds[i];

            VkBufferCopy copy = {
               .dstOffset = (i - last_index) * max_size,
               .size = sizes[i],
            };
            vkCmdCopyBuffer(replayer->command_buffer, build->as_storage->buffer, accel_struct_download->buffer, 1,
                            &copy);

            if (i - last_index + 1 >= GAMMA_AS_DOWNLOAD_BATCH_SIZE || i == permuted_builds.size() - 1) {
               gamma_check_vk_result(vkEndCommandBuffer(replayer->command_buffer));
               gamma_check_vk_result(vkQueueSubmit(replayer->queue, 1, &submitInfo, VK_NULL_HANDLE));
               gamma_check_vk_result(vkDeviceWaitIdle(replayer->device));

               uint32_t first_index = last_index;
               for (; last_index <= i; last_index++) {
                  const uint8_t *data = (uint8_t *)accel_struct_download->map;
                  data += (last_index - first_index) * max_size;
                  if (replayer->driver == VK_DRIVER_ID_MESA_RADV)
                     replayer->results[inv_permutation[last_index]].driver_stats = gamma_get_bvh_stats_radv(data);
               }

               if (i != permuted_builds.size() - 1) {
                  gamma_check_vk_result(vkResetCommandPool(replayer->device, replayer->command_pool, 0));
                  gamma_check_vk_result(vkBeginCommandBuffer(replayer->command_buffer, &begin_info));
               }
            }
         }
      }
   }
}
