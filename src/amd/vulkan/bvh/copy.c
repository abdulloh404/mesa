/*
 * Copyright © 2022 Bas Nieuwenhuizen
 *
 * SPDX-License-Identifier: MIT
 */

#include "bvh_defines.h"
#include "ctn_nir_intrinsics.h"

#define VK_USED_BUILD_FLAGS (RADV_BUILD_FLAG_BVH8)

#include "c_bvh_helpers.h"

nir_constant struct {
   uint32_t subgroup_size;
   uint32_t bvh_bounds_offset;
   uint32_t build_flags;
   uint32_t root_flags_offset;
   uint32_t morton_sort_wg_size;
   uint32_t morton_sort_kvs_per_thread;
} spec_constants;

nir_push_const struct copy_args args;

__attribute__((__compute_entry)) void
main()
{
   unsigned3 num_workgroups = load_num_workgroups();
   unsigned3 invocation_id = load_global_invocation_id();

   uint32_t global_id = invocation_id.x;
   uint64_t total_lanes = (uint64_t)num_workgroups.x * 64;

   uint64_t copy_src_addr = (uint64_t)args.src_addr;
   uint64_t copy_dst_addr = (uint64_t)args.dst_addr;

   if (args.mode == RADV_COPY_MODE_DESERIALIZE) {
      nir_global struct radv_accel_struct_serialization_header *ser_header =
         (struct radv_accel_struct_serialization_header *)args.src_addr;
      copy_src_addr +=
         sizeof(struct radv_accel_struct_serialization_header) + ser_header->instance_count * sizeof(uint64_t);
   }

   nir_global struct radv_accel_struct_header *header = (struct radv_accel_struct_header *)(copy_src_addr);
   uint64_t size = header->compacted_size;

   if (args.mode == RADV_COPY_MODE_SERIALIZE) {
      uint64_t instance_count = header->instance_count;

      copy_dst_addr += sizeof(struct radv_accel_struct_serialization_header) + instance_count * sizeof(uint64_t);

      if (global_id == 0) {
         nir_global struct radv_accel_struct_serialization_header *ser_header =
            (struct radv_accel_struct_serialization_header *)args.dst_addr;
         ser_header->serialization_size = header->serialization_size;
         ser_header->compacted_size = size;
         ser_header->instance_count = instance_count;
      }
   }

   nir_global unsigned4 *src = (unsigned4 *)copy_src_addr;
   nir_global unsigned4 *dst = (unsigned4 *)copy_dst_addr;

   for (uint64_t i = global_id; i * sizeof(unsigned4) < size; i += total_lanes)
      dst[i] = src[i];
}
