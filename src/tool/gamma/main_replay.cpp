/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "vulkan/vulkan_core.h"
#include "gamma_replayer.h"

enum gamma_benchmark_mode {
   gamma_benchmark_mode_build_time,
   gamma_benchmark_mode_compacted_size,
};

uint64_t
replay_build_time(gamma_replayer *replayer, gamma_acceleration_structure_build *build,
                  gamma_built_acceleration_structure *built_as)
{
   VkCommandBufferBeginInfo begin_info = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   vkBeginCommandBuffer(replayer->command_buffer, &begin_info);
   vkCmdWriteTimestamp(replayer->command_buffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, replayer->query_pool, 0);
   replayer->build(build, built_as);
   vkCmdWriteTimestamp(replayer->command_buffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, replayer->query_pool, 1);
   vkEndCommandBuffer(replayer->command_buffer);

   VkSubmitInfo submitInfo = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1,
      .pCommandBuffers = &replayer->command_buffer,
   };
   vkQueueSubmit(replayer->queue, 1, &submitInfo, VK_NULL_HANDLE);
   vkDeviceWaitIdle(replayer->device);

   uint64_t timestamps[2];
   vkGetQueryPoolResults(replayer->device, replayer->query_pool, 0, 2, sizeof(timestamps), timestamps, sizeof(uint64_t),
                         VK_QUERY_RESULT_64_BIT);

   return (timestamps[1] - timestamps[0]) * replayer->timestamp_period;
}

uint64_t
replay_compacted_size(gamma_replayer *replayer, gamma_acceleration_structure_build *build,
                      gamma_built_acceleration_structure *built_as)
{
   VkCommandBufferBeginInfo begin_info = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   vkBeginCommandBuffer(replayer->command_buffer, &begin_info);
   replayer->build(build, built_as);
   vkCmdPipelineBarrier(replayer->command_buffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 0, nullptr);
   replayer->vkCmdWriteAccelerationStructuresPropertiesKHR(replayer->command_buffer, 1, &built_as->structure,
                                                           VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR,
                                                           replayer->query_pool, 0);
   vkEndCommandBuffer(replayer->command_buffer);

   VkSubmitInfo submitInfo = {
      .commandBufferCount = 1,
      .pCommandBuffers = &replayer->command_buffer,
   };
   vkQueueSubmit(replayer->queue, 1, &submitInfo, VK_NULL_HANDLE);
   vkDeviceWaitIdle(replayer->device);

   uint64_t result;
   vkGetQueryPoolResults(replayer->device, replayer->query_pool, 0, 1, sizeof(result), &result, sizeof(uint64_t),
                         VK_QUERY_RESULT_64_BIT);

   return result;
}

int
main(int argc, char **argv)
{
   gamma_benchmark_mode mode = gamma_benchmark_mode_build_time;
   uint32_t num_test_runs = 5;
   char *out = NULL;
   char *in = NULL;

   for (int i = 1; i < argc; i++) {
      if (!strcmp(argv[i], "--help")) {
         in = NULL;
         break;
      }
      if (!strcmp(argv[i], "--build-time")) {
         mode = gamma_benchmark_mode_build_time;
         continue;
      }
      if (!strcmp(argv[i], "--compacted-size")) {
         mode = gamma_benchmark_mode_compacted_size;
         continue;
      }
      if (!strcmp(argv[i], "--test-runs")) {
         if (i == argc - 1)
            break;
         num_test_runs = atoi(argv[++i]);
         continue;
      }
      if (!strcmp(argv[i], "-o")) {
         if (i >= argc - 1)
            break;
         out = argv[++i];
         continue;
      }
      if (!strcmp(argv[i], "-i"))
         i++;
      in = argv[i];
   }

   if (!num_test_runs || !in || !out) {
      fprintf(stderr,
              "Usage: %s <mode> [--test-runs N] <-o csvfile> infile\n"
              "mode must be one of the following:\n"
              "  --build-time: Measure time to build acceleration structures (default)\n"
              "  --compacted-size: Measure compacted size of acceleration structures\n"
              "csvfile is an optional path to a .csv file to dump benchmark results to.\n"
              "Arguments can occur in any order. Input files may also be explicitly prefixed with -i.\n",
              argv[0]);
      return 1;
   }

   gamma_replayer replayer = gamma_replayer();
   gamma_replay_callback replay_cb = NULL;
   if (mode == gamma_benchmark_mode_compacted_size) {
      gamma_replayer_init(&replayer, gamma_result_unit::nanoseconds,
                          VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, 1);
      replay_cb = replay_compacted_size;
   } else {
      gamma_replayer_init(&replayer, gamma_result_unit::nanoseconds, VK_QUERY_TYPE_TIMESTAMP, 2);
      replay_cb = replay_build_time;
   }

   replayer.export_csv = out;

   FILE *f = fopen(in, "rb");
   if (!f) {
      fprintf(stderr, "Failed to open file %s.\n", in);
      return 1;
   }
   FILE *outfile = fopen(out, "w");
   if (!outfile) {
      fprintf(stderr, "Failed to open file %s.\n", out);
      return 1;
   }

   replayer.load(f);
   fclose(f);

   if (replayer.builds.empty()) {
      fprintf(stderr, "No acceleration structure build info found in %s.\n", in);
      return 1;
   }

   if (replayer.builds.empty()) {
      fprintf(stderr, "Info: No portable trace data detected, converting on the fly.\n");
      return 1;
   }

   gamma_replayer_run(&replayer, num_test_runs, replay_cb);

   replayer.print_results(outfile);
   fclose(outfile);
}
