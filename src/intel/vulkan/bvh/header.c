/* Copyright © 2024 Valve Corporation
 * Copyright © 2024 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "ctn_nir_intrinsics.h"

nir_constant struct {
   unsigned subgroup_size;
   unsigned bvh_bounds_offset;
   unsigned build_flags;
   unsigned root_flags_offset;
   unsigned morton_sort_wg_size;
   unsigned morton_sort_kvs_per_thread;
} spec_constants;

#include "anv_bvh_defines.h"
#define VK_USED_BUILD_FLAGS (0)
#include "anv_bvh_helpers_c.h"

nir_push_const struct header_args args;

__attribute__((__compute_entry)) void
main()
{
   uint64_t compacted_size = args.bvh_size;
   if (args.is_compacted == (uint8_t)1) {
      compacted_size =
         args.bvh_offset + args.src->dst_node_offset * ANV_RT_BLOCK_SIZE;
   }

   uint64_t serialization_size = compacted_size +
      sizeof(struct vk_accel_struct_serialization_header) + sizeof(uint64_t) *
      args.instance_count;

   args.dst->compacted_size = compacted_size;
   args.dst->size = compacted_size;
   args.dst->serialization_size = serialization_size;
   args.dst->self_ptr = (uint64_t)args.dst;
   args.dst->instance_count = args.instance_count;
   args.dst->instance_leaves_offset = args.instance_leaves_offset;

   /* 128 is local_size_x in copy.comp shader, 16bytes is the amount of data
    * copied by each iteration of that shader's loop
    */
   args.dst->copy_dispatch_size[0] =
      (uint32_t)DIV_ROUND_UP(compacted_size, 16 * 128);
   args.dst->copy_dispatch_size[1] = 1;
   args.dst->copy_dispatch_size[2] = 1;
#if GFX_VERx10 >= 300
   args.dst->enable_64b_rt = 1;
#else
   args.dst->enable_64b_rt = 0;
#endif
}
