/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#extension GL_EXT_shader_atomic_float2 : require

#include "vk_bvh_defines.h"

/* The driver specialization might use additional flags. */
#ifndef VK_USED_BUILD_FLAGS
#define VK_USED_BUILD_FLAGS VK_BIN_SPLIT_BUILD_FLAGS
#endif
#include "vk_bvh_helpers.h"

layout(local_size_x = VK_BVH_PARTITION_BINS, local_size_y = 1, local_size_z = 1) in;

layout(push_constant) uniform CONSTS {
   bin_split_args args;
};

struct vk_subtree {
   vk_aabb bounds;
   uint32_t first_bin;
   uint32_t bin_counts_minus_one;
   uint32_t path;
   uint32_t first_combined_bin_axis;
};

/* This only limits how many splits can be performed per iteration unless the bin count along an axis is larger. */
#define VK_MAX_COMBINED_BIN_COUNT 256
shared vk_bin combined_bins[VK_MAX_COMBINED_BIN_COUNT];
shared uint32_t combined_bin_count;
shared vk_bin combined_bins_backwards_scan[VK_MAX_COMBINED_BIN_COUNT];

#define VK_MAX_SUBTREE_COUNT 256
shared vk_subtree subtrees[VK_MAX_SUBTREE_COUNT];
shared uint32_t subtree_count;

shared uint32_t split_indices[VK_MAX_SUBTREE_COUNT / VK_BVH_TARGET_SPLIT_BINS];
shared uint32_t split_count;

/* specialization: Estimated cost of traversing a subtree. */
float driver_estimate_subtree_traversal_cost(uint32_t primitive_count);

void
main(void)
{
   uint32_t global_id = gl_LocalInvocationID.x;

   vk_bins_header bins_header = DEREF(REF(vk_bins_header)(args.bins));
   vk_bin bin = DEREF(INDEX(vk_bin, args.bins + SIZEOF(vk_bins_header), global_id));

   uvec3 bin_indices_vec;
   bin_indices_vec.x = global_id % bins_header.counts.x;
   bin_indices_vec.y = (global_id / bins_header.counts.x) % bins_header.counts.y;
   bin_indices_vec.z = global_id / (bins_header.counts.x * bins_header.counts.y);
   uint32_t bin_indices = bin_indices_vec.x | (bin_indices_vec.y << 10) | (bin_indices_vec.z << 20);

   if (global_id == 0) {
      vk_aabb bvh_bounds;
      bvh_bounds.min.x = from_emulated_float(DEREF(args.header).min_bounds[0]);
      bvh_bounds.min.y = from_emulated_float(DEREF(args.header).min_bounds[1]);
      bvh_bounds.min.z = from_emulated_float(DEREF(args.header).min_bounds[2]);
      bvh_bounds.max.x = from_emulated_float(DEREF(args.header).max_bounds[0]);
      bvh_bounds.max.y = from_emulated_float(DEREF(args.header).max_bounds[1]);
      bvh_bounds.max.z = from_emulated_float(DEREF(args.header).max_bounds[2]);

      subtrees[0].bounds = bvh_bounds;
      subtrees[0].first_bin = 0;
      subtrees[0].bin_counts_minus_one = (bins_header.counts.x - 1) | ((bins_header.counts.y - 1) << 10) | ((bins_header.counts.z - 1) << 20);
      subtrees[0].path = 1;

      subtree_count = 1;
   }

   uint32_t subtree_index = 0;

   while (true) {
      vk_bin null_bin;
      null_bin.bounds.min = vec3(INFINITY);
      null_bin.bounds.max = vec3(-INFINITY);
      null_bin.primitive_count = 0;

      if (global_id < VK_MAX_COMBINED_BIN_COUNT)
         combined_bins[global_id] = null_bin;

      if (global_id == 0) {
         combined_bin_count = 0;
         split_count = 0;
      }

      barrier();

      if (global_id < subtree_count) {
         vk_subtree subtree = subtrees[global_id];
         vec3 extent = subtree.bounds.max - subtree.bounds.min;
         float max_extent = max(extent.x, max(extent.y, extent.z));
         uint32_t axis = 0xf;
         for (uint32_t i = 0; i < 3; i++) {
            if (extent[i] != max_extent || ((subtree.bin_counts_minus_one >> (i * 10)) & 0x3ff) < VK_BVH_TARGET_SPLIT_BINS - 1)
               continue;

            axis = i;
            break;
         }

         uint32_t first_combined_bin_axis = (axis << 10);
         if (axis != 0xf) {
            uint32_t subtree_combined_bin_count = ((subtree.bin_counts_minus_one >> (axis * 10)) & 0x3ff) + 1;
            uint32_t first_combined_bin = atomicAdd(combined_bin_count, subtree_combined_bin_count);
            first_combined_bin_axis |= first_combined_bin;
            if (first_combined_bin + subtree_combined_bin_count > VK_MAX_COMBINED_BIN_COUNT || findMSB(subtree.path) >= 24)
               first_combined_bin_axis = 0xf << 10;
            else
               split_indices[atomicAdd(split_count, 1)] = global_id;
         }
         subtrees[global_id].first_combined_bin_axis = first_combined_bin_axis;
      }

      barrier();

      if (bin.primitive_count != 0) {
         vk_subtree subtree = subtrees[subtree_index];
         uint32_t axis = (subtree.first_combined_bin_axis >> 10) & 0xf;
         if (axis != 0xf) {
            uint32_t first_bin = (subtree.first_bin >> (axis * 10)) & 0x3ff;
            uint32_t target = (subtree.first_combined_bin_axis & 0x3ff) + (((bin_indices >> (axis * 10)) & 0x3ff) - first_bin);

            atomicMin(combined_bins[target].bounds.min.x, bin.bounds.min.x);
            atomicMin(combined_bins[target].bounds.min.y, bin.bounds.min.y);
            atomicMin(combined_bins[target].bounds.min.z, bin.bounds.min.z);
            atomicMax(combined_bins[target].bounds.max.x, bin.bounds.max.x);
            atomicMax(combined_bins[target].bounds.max.y, bin.bounds.max.y);
            atomicMax(combined_bins[target].bounds.max.z, bin.bounds.max.z);
            atomicAdd(combined_bins[target].primitive_count, bin.primitive_count);
         }
      }

      uint32_t prev_subtree_count = subtree_count;

      barrier();

      if (split_count < VK_BVH_TARGET_SPLIT_BINS) {
         for (uint32_t i = gl_SubgroupID; i < split_count; i += gl_NumSubgroups) {
            vk_subtree subtree = subtrees[split_indices[i]];
            uint32_t axis = (subtree.first_combined_bin_axis >> 10) & 0xf;
            uint32_t first_combined_bin = subtree.first_combined_bin_axis & 0x3ff;
            uint32_t bin_count = ((subtree.bin_counts_minus_one >> (axis * 10)) & 0x3ff) + 1;

            vk_bin acc;

            for (uint32_t j = 0; j < DIV_ROUND_UP(bin_count, gl_SubgroupSize); j++) {
               uint32_t rel_index = j * gl_SubgroupSize + gl_SubgroupInvocationID;
               uint32_t src_index = first_combined_bin + bin_count - 1 - rel_index;
               vk_bin src = combined_bins[src_index];

               vk_bin scan;
               scan.bounds.min = subgroupInclusiveMin(src.bounds.min);
               scan.bounds.max = subgroupInclusiveMax(src.bounds.max);
               scan.primitive_count = subgroupInclusiveAdd(src.primitive_count);

               if (j > 0) {
                  scan.bounds.min = min(scan.bounds.min, acc.bounds.min);
                  scan.bounds.max = max(scan.bounds.max, acc.bounds.max);
                  scan.primitive_count += acc.primitive_count;
               }
               acc.bounds.min = subgroupBroadcast(scan.bounds.min, gl_SubgroupSize - 1);
               acc.bounds.max = subgroupBroadcast(scan.bounds.max, gl_SubgroupSize - 1);
               acc.primitive_count = subgroupBroadcast(scan.primitive_count, gl_SubgroupSize - 1);

               if (rel_index < bin_count - 1) {
                  combined_bins_backwards_scan[src_index - 1].primitive_count = scan.primitive_count;
                  if (scan.primitive_count > 0)
                     combined_bins_backwards_scan[src_index - 1].bounds = scan.bounds;
               }
            }
         }
      } else {
         if (global_id < split_count) {
            vk_subtree subtree = subtrees[split_indices[global_id]];
            uint32_t axis = (subtree.first_combined_bin_axis >> 10) & 0xf;
            uint32_t first_combined_bin = subtree.first_combined_bin_axis & 0x3ff;

            vk_bin acc = null_bin;

            uint32_t bin_count = ((subtree.bin_counts_minus_one >> (axis * 10)) & 0x3ff) + 1;
            for (uint32_t i = bin_count - 1; i > 0; i--) {
               if (combined_bins[first_combined_bin + i].primitive_count > 0) {
                  acc.bounds.min = min(acc.bounds.min, combined_bins[first_combined_bin + i].bounds.min);
                  acc.bounds.max = max(acc.bounds.max, combined_bins[first_combined_bin + i].bounds.max);
                  acc.primitive_count += combined_bins[first_combined_bin + i].primitive_count;
               }

               combined_bins_backwards_scan[first_combined_bin + i - 1].primitive_count = acc.primitive_count;
               if (acc.primitive_count > 0)
                  combined_bins_backwards_scan[first_combined_bin + i - 1].bounds = acc.bounds;
            }
         }
      }

      barrier();

      if (split_count < VK_BVH_TARGET_SPLIT_BINS) {
         for (uint32_t i = gl_SubgroupID; i < split_count; i += gl_NumSubgroups) {
            uint32_t split_index = split_indices[i];
            vk_subtree subtree = subtrees[split_index];
            uint32_t axis = (subtree.first_combined_bin_axis >> 10) & 0xf;
            uint32_t first_combined_bin = subtree.first_combined_bin_axis & 0x3ff;
            uint32_t bin_count = ((subtree.bin_counts_minus_one >> (axis * 10)) & 0x3ff) + 1;

            float min_sah = INFINITY;
            uint32_t best_split = 0xffffffff;

            vk_bin acc;

            vk_aabb best_left_bounds;
            vk_aabb best_right_bounds;

            for (uint32_t j = 0; j < DIV_ROUND_UP(bin_count - 1, gl_SubgroupSize); j++) {
               uint32_t rel_index = j * gl_SubgroupSize + gl_SubgroupInvocationID;
               uint32_t src_index = first_combined_bin + rel_index;
               vk_bin src = combined_bins[src_index];
               vk_bin right = combined_bins_backwards_scan[src_index];

               vk_bin scan;
               scan.bounds.min = subgroupInclusiveMin(src.bounds.min);
               scan.bounds.max = subgroupInclusiveMax(src.bounds.max);
               scan.primitive_count = subgroupInclusiveAdd(src.primitive_count);

               if (j > 0) {
                  scan.bounds.min = min(scan.bounds.min, acc.bounds.min);
                  scan.bounds.max = max(scan.bounds.max, acc.bounds.max);
                  scan.primitive_count += acc.primitive_count;
               }
               acc.bounds.min = subgroupBroadcast(scan.bounds.min, gl_SubgroupSize - 1);
               acc.bounds.max = subgroupBroadcast(scan.bounds.max, gl_SubgroupSize - 1);
               acc.primitive_count = subgroupBroadcast(scan.primitive_count, gl_SubgroupSize - 1);

               float sah = aabb_half_surface_area(scan.bounds) * scan.primitive_count +
                           aabb_half_surface_area(right.bounds) * right.primitive_count;

               if (scan.primitive_count == 0 || right.primitive_count == 0 || rel_index >= bin_count - 1)
                  sah = INFINITY;

               min_sah = min(min_sah, subgroupMin(sah));

               uvec4 min_ballot = subgroupBallot(sah == min_sah);
               if (min_ballot != uvec4(0) && min_sah != INFINITY) {
                  uint32_t min_invocation = subgroupBallotFindLSB(min_ballot);
                  best_split = j * gl_SubgroupSize + min_invocation;
                  best_left_bounds.min = subgroupShuffle(scan.bounds.min, min_invocation);
                  best_left_bounds.max = subgroupShuffle(scan.bounds.max, min_invocation);
                  best_right_bounds.min = subgroupShuffle(right.bounds.min, min_invocation);
                  best_right_bounds.max = subgroupShuffle(right.bounds.max, min_invocation);
               }
            }

            if (subgroupElect()) {
               if (best_split != 0xffffffff) {
                  uint32_t right_subtree_index = atomicAdd(subtree_count, 1);
                  if (right_subtree_index < VK_MAX_SUBTREE_COUNT) {
                     subtrees[split_index].bounds = best_left_bounds;
                     subtrees[split_index].bin_counts_minus_one = (subtree.bin_counts_minus_one & ~(0x3ff << (axis * 10))) | (best_split << (axis * 10));
                     subtrees[split_index].path = subtree.path << 1;
                     subtrees[split_index].first_combined_bin_axis = subtree.first_combined_bin_axis | (right_subtree_index << 14);

                     subtrees[right_subtree_index].bounds = best_right_bounds;
                     subtrees[right_subtree_index].first_bin = subtree.first_bin + ((best_split + 1) << (axis * 10));
                     subtrees[right_subtree_index].bin_counts_minus_one = (subtree.bin_counts_minus_one & ~(0x3ff << (axis * 10))) |
                                                                          ((bin_count - best_split - 2) << (axis * 10));
                     subtrees[right_subtree_index].path = (subtree.path << 1) | 1;
                  }
               }
            }
         }
      } else {
         if (global_id < split_count) {
            uint32_t split_index = split_indices[global_id];
            vk_subtree subtree = subtrees[split_index];
            uint32_t axis = (subtree.first_combined_bin_axis >> 10) & 0xf;
            uint32_t first_combined_bin = subtree.first_combined_bin_axis & 0x3ff;

            vk_bin left = null_bin;
            vk_aabb best_left_bounds;
            vk_aabb best_right_bounds;

            uint32_t bin_count = ((subtree.bin_counts_minus_one >> (axis * 10)) & 0x3ff) + 1;
            float min_sah = INFINITY;
            uint32_t best_split = 0xffffffff;
            for (uint32_t i = 0; i < bin_count - 1; i++) {
               if (combined_bins[first_combined_bin + i].primitive_count > 0) {
                  left.bounds.min = min(left.bounds.min, combined_bins[first_combined_bin + i].bounds.min);
                  left.bounds.max = max(left.bounds.max, combined_bins[first_combined_bin + i].bounds.max);
                  left.primitive_count += combined_bins[first_combined_bin + i].primitive_count;
               }

               if (left.primitive_count == 0)
                  continue;

               vk_bin right = combined_bins_backwards_scan[first_combined_bin + i];

               if (right.primitive_count == 0)
                  continue;

               float sah = aabb_half_surface_area(left.bounds) * driver_estimate_subtree_traversal_cost(left.primitive_count) +
                           aabb_half_surface_area(right.bounds) * driver_estimate_subtree_traversal_cost(right.primitive_count);
               if (sah < min_sah) {
                  min_sah = sah;
                  best_split = i;

                  best_left_bounds = left.bounds;
                  best_right_bounds = right.bounds;
               }
            }

            if (best_split != 0xffffffff) {
               uint32_t right_subtree_index = atomicAdd(subtree_count, 1);
               if (right_subtree_index < VK_MAX_SUBTREE_COUNT) {
                  subtrees[split_index].bounds = best_left_bounds;
                  subtrees[split_index].bin_counts_minus_one = (subtree.bin_counts_minus_one & ~(0x3ff << (axis * 10))) | (best_split << (axis * 10));
                  subtrees[split_index].path = subtree.path << 1;
                  subtrees[split_index].first_combined_bin_axis = subtree.first_combined_bin_axis | (right_subtree_index << 14);

                  subtrees[right_subtree_index].bounds = best_right_bounds;
                  subtrees[right_subtree_index].first_bin = subtree.first_bin + ((best_split + 1) << (axis * 10));
                  subtrees[right_subtree_index].bin_counts_minus_one = (subtree.bin_counts_minus_one & ~(0x3ff << (axis * 10))) |
                                                                       ((bin_count - best_split - 2) << (axis * 10));
                  subtrees[right_subtree_index].path = (subtree.path << 1) | 1;
               }
            }
         }
      }

      barrier();

      if (subtree_count == prev_subtree_count)
         break;

      if (bin.primitive_count != 0) {
         vk_subtree subtree = subtrees[subtree_index];
         uint32_t axis = (subtree.first_combined_bin_axis >> 10) & 0xf;
         if (axis != 0xf) {
            uint32_t first_bin = (subtree.first_bin >> (axis * 10)) & 0x3ff;
            uint32_t bin_count = ((subtree.bin_counts_minus_one >> (axis * 10)) & 0x3ff) + 1;
            if (((bin_indices >> (axis * 10)) & 0x3ff) >= first_bin + bin_count)
               subtree_index = subtree.first_combined_bin_axis >> 14;
         }
      }

      if (subtree_count > VK_MAX_SUBTREE_COUNT)
         break;
   }

   vk_bin new_bin;
   new_bin.bounds = subtrees[subtree_index].bounds;

   uint32_t path_length = findMSB(subtrees[subtree_index].path);
   new_bin.primitive_count = (subtrees[subtree_index].path << (32 - path_length)) | path_length;
   DEREF(INDEX(vk_bin, args.bins + SIZEOF(vk_bins_header), global_id)) = new_bin;
}
