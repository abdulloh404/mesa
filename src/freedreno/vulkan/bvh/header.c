/*
 * Copyright © 2024 Valve Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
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

__attribute__((__workgroup_size(1, 1, 1)));

#include "tu_bvh_defines.h"
#define VK_USED_BUILD_FLAGS (0)
#include "vk_bvh_helpers_c.h"

nir_push_const struct header_args args;

__attribute__((__compute_entry)) void
main()
{
   uint32_t compacted_size = args.bvh_offset + args.src->dst_node_offset * sizeof(struct tu_internal_node);

   uint32_t serialization_size = compacted_size + sizeof(uint64_t) * args.instance_count;

   uint32_t size = serialization_size - sizeof(struct vk_accel_struct_serialization_header) -
                   sizeof(uint64_t) * args.instance_count;

   args.dst->compacted_size = compacted_size;

   args.dst->copy_dispatch_size[0] = DIV_ROUND_UP(compacted_size, 16 * 128);
   args.dst->copy_dispatch_size[1] = 1;
   args.dst->copy_dispatch_size[2] = 1;

   args.dst->serialization_size = serialization_size;

   args.dst->size = size;
}
