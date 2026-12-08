/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ctn_nir_intrinsics.h"

nir_constant struct {
   uint32_t subgroup_size;
   uint32_t bvh_bounds_offset;
   uint32_t build_flags;
   uint32_t root_flags_offset;
   uint32_t morton_sort_wg_size;
   uint32_t morton_sort_kvs_per_thread;
} spec_constants;

#include "vk_bvh_defines.h"
#define VK_USED_BUILD_FLAGS VK_ID_PREFIX_SUM_BUILD_FLAGS
#define VK_USE_PREFIX_SCAN
#define VK_WORKGROUP_SIZE PAIR_TRIANGLES_WORKGROUP_SIZE
#include "vk_bvh_helpers_c.h"

__attribute__((__workgroup_size(PAIR_TRIANGLES_WORKGROUP_SIZE, 1, 1)));

nir_push_const struct id_prefix_sum_args args;

__attribute__((__compute_entry)) void
main()
{
   unsigned3 global_invocation_id = load_global_invocation_id();
   uint32_t global_id = global_invocation_id.x;
   uint32_t active_leaf_count = args.header->tmp_active_leaf_count;

   key32_id_pair key32_id;
   key64_id_pair key64_id;
   uint32_t id = VK_BVH_INVALID_NODE;
   if (global_id < active_leaf_count) {
      if (VK_TEST_BUILD_FLAG_64BIT_KEYS) {
         key64_id = ((nir_global struct key64_id_pair *)args.src_ids)[global_id];
         id = key64_id.id;
      } else {
         key32_id = ((nir_global struct key32_id_pair *)args.src_ids)[global_id];
         id = key32_id.id;
      }
   }

   uint32_t dst_id_index = vk_prefix_scan(ballot(id != VK_BVH_INVALID_NODE), args.prefix_scan_partitions, global_id);

   if (id != VK_BVH_INVALID_NODE) {
      if (VK_TEST_BUILD_FLAG_64BIT_KEYS)
         ((nir_global struct key64_id_pair *)args.src_ids)[global_id] = key64_id;
      else
         ((nir_global struct key32_id_pair *)args.src_ids)[global_id] = key32_id;
   }

   if (global_id == active_leaf_count - 1)
      args.header->active_leaf_count = id != VK_BVH_INVALID_NODE ? dst_id_index + 1 : dst_id_index;
}
