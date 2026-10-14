

#include "gamma_replayer.h"
#include "vulkan/vulkan_core.h"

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
      gamma_acceleration_structure_geometry_info *geom = (gamma_acceleration_structure_geometry_info *)geom_iter;
      geom_iter += sizeof(gamma_acceleration_structure_geometry_info);
      switch (header->geometry_type) {
      case VK_GEOMETRY_TYPE_TRIANGLES_KHR:
         geom_iter += geom->primitive_count * sizeof(gamma_acceleration_structure_triangle_primitive);
         prim_data_size += geom->primitive_count * 9 * sizeof(float);
         break;
      case VK_GEOMETRY_TYPE_AABBS_KHR:
         geom_iter += geom->primitive_count * sizeof(gamma_acceleration_structure_aabb_primitive);
         prim_data_size += geom->primitive_count * 6 * sizeof(float);
         break;
      case VK_GEOMETRY_TYPE_INSTANCES_KHR:
         geom_iter += geom->primitive_count * sizeof(VkAccelerationStructureInstanceKHR);
         prim_data_size += geom->primitive_count * sizeof(VkAccelerationStructureInstanceKHR);
         break;
      default:
         assert(!"gamma: Unhandled geometry type!\n");
      }
      total_prim_count += geom->primitive_count;
   }

   if (prim_data_size == 0)
      return;

   prim_data = malloc(prim_data_size);

   geom_iter = geom_data;
   prim_data_size = 0;
   for (uint32_t i = 0; i < header->geometry_count; ++i) {
      geom_infos[i].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
      geom_infos[i].geometryType = header->geometry_type;

      gamma_acceleration_structure_geometry_info *geom = (gamma_acceleration_structure_geometry_info *)geom_iter;
      geom_infos[i].flags = geom->geometry_flags;
      range_infos[i] = {
         .primitiveCount = geom->primitive_count,
      };

      geom_iter += sizeof(gamma_acceleration_structure_geometry_info);
      void *src_prim_data = geom_iter;
      size_t prim_size = geom->primitive_count;

      switch (header->geometry_type) {
      case VK_GEOMETRY_TYPE_TRIANGLES_KHR:
         prim_size *= sizeof(gamma_acceleration_structure_triangle_primitive);
         geom_infos[i].geometry.triangles = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
            .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
            .vertexData = {.deviceAddress = prim_data_size},
            .vertexStride = 3 * sizeof(float),
            .maxVertex = geom->primitive_count * 3,
            .indexType = VK_INDEX_TYPE_NONE_KHR,
         };
         break;
      case VK_GEOMETRY_TYPE_AABBS_KHR:
         prim_size *= sizeof(gamma_acceleration_structure_aabb_primitive);
         geom_infos[i].geometry.aabbs = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR,
            .data = {.deviceAddress = prim_data_size},
            .stride = 6 * sizeof(float),
         };
         break;
      case VK_GEOMETRY_TYPE_INSTANCES_KHR:
         prim_size *= sizeof(VkAccelerationStructureInstanceKHR);
         geom_infos[i].geometry.instances = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR,
            .data = {.deviceAddress = prim_data_size},
         };
         break;
      default:
         assert(!"gamma: Unhandled geometry type!\n");
      }
      memcpy((char *)prim_data + prim_data_size, src_prim_data, prim_size);
      geom_iter += prim_size;
      prim_data_size += prim_size;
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
}

void
gamma_replayer::print_results(FILE *dst)
{
   uint64_t best_per_as_result = ~0U;
   uint64_t average_per_as_result = 0;
   uint64_t total_variance = 0;
   uint64_t worst_per_as_result = 0;

   fprintf(dst, "Average,Worst,Best,PrimCount,Index");
   if (print_verbose) {
      for (uint32_t i = 0; i < results.size(); ++i) {
         fprintf(dst, ",Run %u", i);
      }
   }
   fprintf(dst, "\n");

   for (uint32_t i = 0; i < builds.size(); ++i) {
      if (!builds[i]->total_prim_count)
         continue;
      if (tlas_only && builds[i]->build_info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR)
         continue;

      uint64_t average_result = 0;
      uint64_t best_result = ~0ULL;
      uint64_t worst_result = 0;

      for (auto &result : results) {
         average_result += result[i];
         best_result = std::min(best_result, result[i]);
         worst_result = std::max(worst_result, result[i]);
      }
      average_result /= results.size();

      fprintf(dst, "%lu,%lu,%lu,%u,%u", average_result, best_result, worst_result, builds[i]->total_prim_count, i);
      if (print_verbose) {
         for (auto &result : results) {
            fprintf(dst, ",%lu", result[i]);
         }
      }
      fprintf(dst, "\n");
   }

   if (builds.empty())
      return;

   if (print_verbose)
      printf("Per-AS results:\n");

   size_t valid_as_count = 0;

   for (uint32_t i = 0; i < builds.size(); ++i) {
      if (!builds[i]->total_prim_count)
         continue;
      if (tlas_only && builds[i]->build_info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR)
         continue;

      uint64_t average_result = 0;
      uint64_t best_result = ~0ULL;
      uint64_t worst_result = 0;
      for (auto &result : results) {
         average_result += result[i];
         best_result = std::min(best_result, result[i]);
         worst_result = std::max(worst_result, result[i]);
      }
      average_result /= results.size();

      uint64_t variance = 0;
      for (auto &result : results) {
         variance += (result[i] - average_result) * (result[i] - average_result);
      }
      variance /= results.size() * results.size();

      uint64_t average_result_per_prim = 0;
      uint64_t best_result_per_prim = 0;
      uint64_t worst_result_per_prim = 0;

      average_result_per_prim = average_result / builds[i]->total_prim_count;
      best_result_per_prim = best_result / builds[i]->total_prim_count;
      worst_result_per_prim = worst_result / builds[i]->total_prim_count;

      if (print_verbose) {
         printf("%s at index %u (%u primitives):\n",
                builds[i]->build_info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR ? "BLAS" : "TLAS", i,
                builds[i]->total_prim_count);
         /* Averaging and best/worst results only make sense for timing */
         if (result_unit == gamma_result_unit::nanoseconds) {
            printf("   Average result: ");
            print_unit(average_result, stdout);
            printf("   (per primitive: ");
            print_unit(average_result_per_prim, stdout);
            printf(")\n");
            printf("   Best result:    ");
            print_unit(best_result, stdout);
            printf("   (per primitive: ");
            print_unit(best_result_per_prim, stdout);
            printf(")\n");
            printf("   Worst result:   ");
            print_unit(worst_result, stdout);
            printf("   (per primitive: ");
            print_unit(worst_result_per_prim, stdout);
            printf(")\n");
         } else {
            print_unit(average_result, stdout);
            printf("   (per primitive: ");
            print_unit(average_result_per_prim, stdout);
            printf(")\n");
         }
      }

      best_per_as_result = std::min(best_per_as_result, best_result);
      average_per_as_result += average_result;
      worst_per_as_result = std::max(worst_per_as_result, worst_result);
      total_variance += variance;
      ++valid_as_count;
   }

   average_per_as_result /= valid_as_count;
   total_variance /= valid_as_count * valid_as_count;

   printf("\nAverages over all ASs:\n");
   if (result_unit == gamma_result_unit::nanoseconds) {
      printf("Average result: \n");
      print_unit(average_per_as_result, (uint64_t)sqrt(total_variance), stdout);
      printf("\nBest result:    \n");
      print_unit(best_per_as_result, stdout);
      printf("\nWorst result:   \n");
      print_unit(worst_per_as_result, stdout);
   } else {
      print_unit(average_per_as_result, stdout);
   }
   printf("\n");
}
void
gamma_replayer::print_unit(uint64_t rawValue, uint64_t sigma, FILE *dst)
{
   switch (result_unit) {
   case gamma_result_unit::nanoseconds:
      if (sigma) {
         uint64_t shift = sigma >= 100 ? std::min((uint64_t)ceil(log10(sigma / 100.0)), 4lu) : 0;
         uint64_t round = (uint64_t)pow(10, shift);
         char format[16];
         snprintf(format, sizeof(format), "%%.%uf(%%lu) ms", (unsigned)(6 - shift));
         fprintf(dst, format, ((double)rawValue / round) * round / 1000000.0, sigma / round);
      } else {
         fprintf(dst, "%.6fms", rawValue / 1000000.0);
      }
      break;
   case gamma_result_unit::bytes:
      fprintf(dst, "%10llu bytes", (unsigned long long)rawValue);
      /* 1GiB */
      if (rawValue > 0x40000000ULL)
         fprintf(dst, "/%8.3f GiB", static_cast<double>(rawValue) / static_cast<double>(0x40000000ULL));
      /* 1 MiB */
      else if (rawValue > 0x100000ULL)
         fprintf(dst, "/%8.3f MiB", static_cast<double>(rawValue) / static_cast<double>(0x100000LL));
      /* 1 KiB */
      else if (rawValue > 1024)
         fprintf(dst, "/%8.3f KiB", static_cast<double>(rawValue) / 1024.0);
   }
}

void
gamma_replayer_init(gamma_replayer *replayer, gamma_result_unit result_unit, VkQueryType type, uint32_t query_count)
{
   const char *device_exts[] = {
      VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
      VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
   };

   VkPhysicalDeviceAccelerationStructureFeaturesKHR accel_struct_features = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
      .pNext = NULL,
      .accelerationStructure = true,
   };

   VkPhysicalDeviceVulkan12Features vk12Features = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
      .pNext = &accel_struct_features,
      .hostQueryReset = true,
      .bufferDeviceAddress = true,
   };

   gamma_device_init(replayer, nullptr, 0, nullptr, ARRAY_SIZE(device_exts), device_exts, nullptr, &vk12Features);

   VkPhysicalDeviceProperties properties;
   vkGetPhysicalDeviceProperties(replayer->pdev, &properties);
   replayer->timestamp_period = properties.limits.timestampPeriod;

   VkQueryPoolCreateInfo query_pool_info = {
      .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
      .queryType = type,
      .queryCount = query_count,
   };
   vkCreateQueryPool(replayer->device, &query_pool_info, NULL, &replayer->query_pool);
   replayer->query_count = query_count;

   VkCommandPoolCreateInfo command_pool_info = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
      .queueFamilyIndex = replayer->queue_family_index,
   };
   vkCreateCommandPool(replayer->device, &command_pool_info, NULL, &replayer->command_pool);
   VkCommandBufferAllocateInfo cmdbuf_alloc_info = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                                    .commandPool = replayer->command_pool,
                                                    .commandBufferCount = 1};
   vkAllocateCommandBuffers(replayer->device, &cmdbuf_alloc_info, &replayer->command_buffer);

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
}

void
gamma_replayer_destroy(gamma_replayer *replayer)
{
   vkFreeCommandBuffers(replayer->device, replayer->command_pool, 1, &replayer->command_buffer);
   vkDestroyCommandPool(replayer->device, replayer->command_pool, NULL);
   vkDestroyQueryPool(replayer->device, replayer->query_pool, NULL);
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
          chunk_header.type >= gamma_chunk_type_driver_start) {
         continue;
      } else if (chunk_header.type == gamma_chunk_type_build_info) {
         std::unique_ptr<gamma_acceleration_structure_build> build = create_acceleration_structure_build();
         char *chunk_data = (char *)malloc(chunk_header.size);
         fread(chunk_data, 1, chunk_header.size, file);
         build->load(chunk_data, chunk_header.size);
         free(chunk_data);
         builds.push_back(std::move(build));
      } else {
         fprintf(stderr, "gamma: Invalid gamma_chunk_type\n");
         return;
      }
   }
}

void
gamma_replayer::build(gamma_acceleration_structure_build *build, gamma_built_acceleration_structure *built_as)
{
   built_as->prim_data =
      gamma_create_backed_buffer(this, build->prim_data_size, gamma_memory_type_device_local,
                                 VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                                    VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                                 false);
   void *prim_data_ptr = upload_memory(built_as->prim_data);

   if (build->build_info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR) {
      memcpy(prim_data_ptr, build->prim_data, build->prim_data_size);
   } else {
      for (size_t instance_offset = 0; instance_offset < build->prim_data_size;
           instance_offset += sizeof(VkAccelerationStructureInstanceKHR)) {
         VkAccelerationStructureInstanceKHR instance;
         memcpy(&instance, (char *)build->prim_data + instance_offset, sizeof(VkAccelerationStructureInstanceKHR));
         instance.accelerationStructureReference =
            built_structures[instance.accelerationStructureReference].as_storage->address;
         memcpy((char *)prim_data_ptr + instance_offset, &instance, sizeof(VkAccelerationStructureInstanceKHR));
      }
   }

   flush_upload_memory();
   finish_upload_memory();

   auto final_geom_infos = build->geom_infos;
   for (auto &info : final_geom_infos) {
      switch (info.geometryType) {
      case VK_GEOMETRY_TYPE_TRIANGLES_KHR:
         info.geometry.triangles.vertexData.deviceAddress += built_as->prim_data->address;
         break;
      case VK_GEOMETRY_TYPE_AABBS_KHR:
         info.geometry.aabbs.data.deviceAddress += built_as->prim_data->address;
         break;
      case VK_GEOMETRY_TYPE_INSTANCES_KHR:
         info.geometry.instances.data.deviceAddress += built_as->prim_data->address;
         break;
      default:
         assert(!"Unhandled geometry type!");
         break;
      }
   }
   build->build_info.pGeometries = final_geom_infos.data();

   std::vector<uint32_t> prim_counts;
   for (auto &range_info : build->range_infos)
      prim_counts.push_back(range_info.primitiveCount);

   VkAccelerationStructureBuildSizesInfoKHR size_info = {
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR,
   };
   this->vkGetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
                                                 &build->build_info, prim_counts.data(), &size_info);

   built_as->as_storage = gamma_create_backed_buffer(
      this, size_info.accelerationStructureSize, gamma_memory_type_device_local,
      VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);
   built_as->build_scratch =
      gamma_create_backed_buffer(this, size_info.buildScratchSize, gamma_memory_type_device_local,
                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false);

   VkAccelerationStructureCreateInfoKHR as_info = {
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
      .buffer = built_as->as_storage->buffer,
      .size = size_info.accelerationStructureSize,
      .type = build->build_info.type,
   };
   this->vkCreateAccelerationStructureKHR(device, &as_info, NULL, &built_as->structure);
   build->build_info.dstAccelerationStructure = built_as->structure;
   build->build_info.scratchData.deviceAddress = built_as->build_scratch->address;

   VkAccelerationStructureBuildRangeInfoKHR *range = build->range_infos.data();
   this->vkCmdBuildAccelerationStructuresKHR(command_buffer, 1, &build->build_info, &range);
}

void
gamma_replayer::destroy_built_as(gamma_built_acceleration_structure *built_as)
{
   this->vkDestroyAccelerationStructureKHR(device, built_as->structure, 0);
}

void
gamma_replayer_run(gamma_replayer *replayer, uint32_t num_test_runs, gamma_replay_callback cb)
{
   replayer->built_structures.clear();
   replayer->results.clear();
   replayer->results.resize(num_test_runs);
   for (uint32_t run = 0; run < num_test_runs; ++run) {
      replayer->results[run].resize(replayer->builds.size());
      replayer->built_structures.resize(replayer->builds.size());

      for (bool blas = true; blas; blas = false) {
         for (unsigned i = 0; i < replayer->builds.size(); ++i) {
            auto &build = replayer->builds[i];
            auto &built_as = replayer->built_structures[i];
            vkResetQueryPool(replayer->device, replayer->query_pool, 0, replayer->query_count);
            vkResetCommandPool(replayer->device, replayer->command_pool, 0);
            if (build->build_info.type == VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR != blas)
               continue;
            replayer->results[run][i] = cb(replayer, build.get(), &built_as);
         }
      }

      for (auto &built_as : replayer->built_structures)
         replayer->destroy_built_as(&built_as);
      replayer->built_structures.clear();
   }
}
