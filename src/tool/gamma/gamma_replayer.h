/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include <filesystem>
#include "util/gamma_format.h"
#include "vulkan/vulkan_core.h"
#include "gamma_device.h"

enum class gamma_result_unit {
   nanoseconds,
   bytes,
};

struct gamma_built_acceleration_structure {
   std::shared_ptr<gamma_backed_buffer> as_storage;
   std::shared_ptr<gamma_backed_buffer> build_scratch;
   std::shared_ptr<gamma_backed_buffer> prim_data;
   VkAccelerationStructureKHR structure;
};

struct gamma_replayer;

struct gamma_acceleration_structure_build {
   gamma_replayer *replayer = nullptr;

   VkAccelerationStructureBuildGeometryInfoKHR build_info;
   std::vector<VkAccelerationStructureGeometryKHR> geom_infos;
   std::vector<VkAccelerationStructureBuildRangeInfoKHR> range_infos;
   void *prim_data;
   size_t prim_data_size;
   uint32_t total_prim_count;

   gamma_acceleration_structure_build(gamma_replayer *replayer);

   void load(char *chunk_data, uint32_t chunk_size);
};

struct gamma_replayer : gamma_device {
   std::filesystem::path path;
   gamma_header header;
   std::vector<std::unique_ptr<gamma_acceleration_structure_build>> builds;

   double timestamp_period;
   VkQueryPool query_pool = VK_NULL_HANDLE;
   VkCommandPool command_pool = VK_NULL_HANDLE;
   uint32_t query_count;

   gamma_result_unit result_unit;
   bool export_csv;
   bool tlas_only;
   bool print_verbose;

   PFN_vkCreateAccelerationStructureKHR vkCreateAccelerationStructureKHR;
   PFN_vkDestroyAccelerationStructureKHR vkDestroyAccelerationStructureKHR;
   PFN_vkGetAccelerationStructureBuildSizesKHR vkGetAccelerationStructureBuildSizesKHR;
   PFN_vkCmdBuildAccelerationStructuresKHR vkCmdBuildAccelerationStructuresKHR;
   PFN_vkCmdWriteAccelerationStructuresPropertiesKHR vkCmdWriteAccelerationStructuresPropertiesKHR;

   std::vector<std::vector<uint64_t>> results;
   std::vector<gamma_built_acceleration_structure> built_structures;

   void print_results(FILE *dst);

   void load(FILE *in);
   void build(gamma_acceleration_structure_build *build, gamma_built_acceleration_structure *built_as);
   void destroy_built_as(gamma_built_acceleration_structure *built_as);

private:
   std::unique_ptr<gamma_acceleration_structure_build> create_acceleration_structure_build()
   {
      return std::make_unique<gamma_acceleration_structure_build>(this);
   }

   void print_unit(uint64_t val, FILE *dst)
   {
      print_unit(val, 0, dst);
   }
   void print_unit(uint64_t val, uint64_t stddev, FILE *dst);
};

void gamma_replayer_init(gamma_replayer *replayer, gamma_result_unit result_unit, VkQueryType type,
                         uint32_t query_count);
void gamma_replayer_destroy(gamma_replayer *replayer);

using gamma_replay_callback = uint64_t (*)(gamma_replayer *, gamma_acceleration_structure_build *build,
                                           gamma_built_acceleration_structure *built_as);

void gamma_replayer_run(gamma_replayer *replayer, uint32_t num_test_runs, gamma_replay_callback build_cb);
