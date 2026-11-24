/*
 * Copyright © 2022 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "bvh_defines.h"
#include "ctn_nir_intrinsics.h"

#define VK_USED_BUILD_FLAGS RADV_COPY_ADDRS_BUILD_FLAGS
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
   uint32_t total_invocations = num_workgroups.x * 64;

   nir_global void *accel_struct_addr = args.mode == RADV_COPY_MODE_SERIALIZE ? args.src_addr : args.dst_addr;
   nir_global void *serialized_addr = args.mode == RADV_COPY_MODE_SERIALIZE ? args.dst_addr : args.src_addr;

   nir_global uint64_t *blas_addrs =
      (uint64_t *)(serialized_addr + sizeof(struct radv_accel_struct_serialization_header));

   struct radv_accel_struct_serialization_header serialization_header =
      *(nir_global struct radv_accel_struct_serialization_header *)serialized_addr;
   struct radv_accel_struct_header header = *(nir_global struct radv_accel_struct_header *)accel_struct_addr;

   for (uint64_t i = global_id; i < serialization_header.instance_count; i += total_invocations) {
      if (RADV_TEST_BUILD_FLAG_BVH8) {
         nir_global uint32_t *instance_offsets = (uint32_t *)(accel_struct_addr + header.leaf_node_offsets_offset);
         nir_global void *instance_addr = accel_struct_addr + header.bvh_offset + instance_offsets[i];
         nir_global struct radv_gfx12_instance_node *instance_node = (struct radv_gfx12_instance_node *)(instance_addr);
         nir_global struct radv_gfx12_instance_node_user_data *instance_data =
            (struct radv_gfx12_instance_node_user_data *)(instance_addr + sizeof(struct radv_gfx12_instance_node));

         if (args.mode == RADV_COPY_MODE_SERIALIZE) {
            blas_addrs[i] = node_to_addr(instance_node->pointer_flags_bvh_addr) - instance_data->bvh_offset;
         } else {
            uint32_t bvh_offset = instance_data->bvh_offset;

            /* Replace the address while keeping the pointer flags. */
            uint64_t pointer_flags_bvh_addr = instance_node->pointer_flags_bvh_addr;
            uint64_t blas_addr = blas_addrs[i];
            instance_node->pointer_flags_bvh_addr =
               (pointer_flags_bvh_addr & 0xFFC0000000000000ul) | addr_to_node(blas_addr + bvh_offset);
         }
      } else {
         nir_global struct radv_bvh_instance_node *instance_nodes =
            (struct radv_bvh_instance_node *)(accel_struct_addr + header.leaf_nodes_offset);

         uint32_t bvh_offset = instance_nodes[i].bvh_offset;
         if (args.mode == RADV_COPY_MODE_SERIALIZE)
            blas_addrs[i] = node_to_addr(instance_nodes[i].bvh_ptr) - bvh_offset;
         else
            instance_nodes[i].bvh_ptr = addr_to_node(blas_addrs[i] + bvh_offset);
      }
   }
}
