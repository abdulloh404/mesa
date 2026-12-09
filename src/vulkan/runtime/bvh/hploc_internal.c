/*
 * Copyright © 2025 Valve Corporation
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


#include "vk_bvh_defines.h"
#define VK_USED_BUILD_FLAGS VK_HPLOC_BUILD_FLAGS
#include "vk_bvh_helpers_c.h"

nir_push_const struct hploc_args args;

uint32_t
delta(uint32_t index)
{
   uint32_t left_index = index;
   uint32_t right_index = index + 1;

   if (VK_TEST_BUILD_FLAG_64BIT_KEYS) {
      nir_global struct key64_id_pair *ids64 = (struct key64_id_pair *)args.ids;
      uint64_t left_key = op_pack_64_2x32_split(
         ids64[left_index].key_lo, ids64[left_index].key_hi);
      uint64_t right_key = op_pack_64_2x32_split(
         ids64[right_index].key_lo, ids64[right_index].key_hi);
      return left_key != right_key ? (32 + (uint32_t)op_ufind_msb(left_key ^ right_key)) : (uint32_t)op_ufind_msb(left_index ^ right_index);
   } else {
      nir_global struct key32_id_pair *ids32 = (struct key32_id_pair *)args.ids;
      uint32_t left_key = ids32[left_index].key;
      uint32_t right_key = ids32[right_index].key;

      return left_key != right_key ? (32 + op_ufind_msb(left_key ^ right_key)) : op_ufind_msb(left_index ^ right_index);
   }
}

#define SEARCH_RADIUS 16

nir_shared uint32_t node_ids[spec_constants.subgroup_size];
nir_shared vk_aabb node_aabbs[spec_constants.subgroup_size];
nir_shared uint32_t candidate_infos[spec_constants.subgroup_size];

__attribute__((__compute_entry)) void
main()
{
   nir_global struct key64_id_pair *ids64 = (struct key64_id_pair *)args.ids;
   nir_global struct key32_id_pair *ids32 = (struct key32_id_pair *)args.ids;

   unsigned3 global_invocation_id = load_global_invocation_id();
   uint32_t global_id = global_invocation_id.x;
   uint32_t active_leaf_count = args.header->active_leaf_count;

   if (active_leaf_count <= 1) {
      if (global_id > 0)
         return;

      args.header->ir_internal_node_count = 1;

      uint32_t child_id = VK_BVH_INVALID_NODE;
      struct vk_ir_node child = { .aabb = { .min = 0.0f, .max = 0.0f } };
      if (active_leaf_count > 0) {
         if (VK_TEST_BUILD_FLAG_64BIT_KEYS)
            child_id = ids64[global_id].id;
       	else
            child_id = ids32[global_id].id;
         child = *(nir_global struct vk_ir_node *)(args.bvh + ir_id_to_offset(child_id));
      }

      nir_global struct vk_ir_box_node *node = (struct vk_ir_box_node *)(args.bvh + args.internal_node_base);
      node->base.aabb = child.aabb;
      node->children[0] = child_id;
      node->children[1] = VK_BVH_INVALID_NODE;
      node->bvh_offset = VK_UNKNOWN_BVH_OFFSET;
      if (VK_TEST_BUILD_FLAG_PROPAGATE_CULL_FLAGS && active_leaf_count > 0)
         node->flags = fetch_child_flags(args.bvh, child_id);

      return;
   }

   /* Start at the leaf nodes which cover only one primitive => start=end. */
   uint32_t range_start = global_id;
   uint32_t range_end = global_id;

   uint32_t internal_node_count = active_leaf_count - 1;

   bool is_active = global_id < active_leaf_count;

   while (vote_any(is_active)) {
      uint32_t parent_index = 0xffffffff;
      if (is_active) {
         /* The parent node has either the index range_start-1 or range_end. Avoid indexing -1 or active_leaf_count. */
         bool use_right_parent = range_start == 0 || (range_end < internal_node_count && delta(range_end) < delta(range_start - 1));

         parent_index = use_right_parent ? range_end : (range_start - 1);
         if (parent_index == internal_node_count) {
            is_active = false;
         } else {
            nir_global uint32_t *ranges = (uint32_t *)args.ranges;
            uint32_t prev_range = deref_atomic(&ranges[parent_index], use_right_parent ? range_start : range_end,
                                               ACCESS_COHERENT, nir_atomic_op_xchg);
            if (prev_range == 0xffffffff) {
               is_active = false;
            } else {
               if (use_right_parent)
                  range_end = prev_range;
               else
                  range_start = prev_range;
            }
         }
      }

      /* Merging phase for every invocation that has a range with more than SUBGROUP_SIZE / 2 nodes.
       * The nodes are merged until the number of nodes is below SUBGROUP_SIZE / 2 which ensures that
       * the invocation handling the parent node can load its child nodes.
       */
      const uint32_t cluster_threshold = spec_constants.subgroup_size / 2;
      uint32_t range_size = range_end - range_start + 1;
      bool range_is_root = vote_any(range_size == active_leaf_count);
      uint64_t cluster_mask = op_pack_64_2x32(((unsigned4)ballot(is_active && (range_is_root || range_size > cluster_threshold))).xy);
      while (cluster_mask != 0) {
         uint32_t cluster_invoc = op_find_lsb(cluster_mask);
         /* Clear the LSB. */
         cluster_mask &= cluster_mask - 1;

         uint32_t start = shuffle(range_start, cluster_invoc);
         uint32_t split = shuffle(parent_index, cluster_invoc);
         uint32_t end = shuffle(range_end, cluster_invoc);

         uint32_t load_index, load_base, index_range;
         if (load_subgroup_invocation() >= cluster_threshold) {
             load_index = load_subgroup_invocation() - cluster_threshold;
             load_base = split + 1;
             index_range = end - split;
         } else {
             load_index = load_subgroup_invocation();
             load_base = start;
             index_range = split + 1 - start;
         }
         uint32_t node_id_index = load_base + load_index;
         uint32_t node_id = VK_BVH_INVALID_NODE;
         if (load_index < index_range) {
            if (VK_TEST_BUILD_FLAG_64BIT_KEYS)
               node_id = ids64[node_id_index].id;
       	   else
               node_id = ids32[node_id_index].id;
       	 }

         unsigned4 node_valid_mask = ballot(node_id != VK_BVH_INVALID_NODE);
         uint32_t node_prefix_sum = ballot_bit_count_exclusive(node_valid_mask);
         uint32_t node_count = ballot_bit_count_reduce(node_valid_mask);
         if (node_id != VK_BVH_INVALID_NODE) {
            node_ids[node_prefix_sum] = node_id;
            node_aabbs[node_prefix_sum] = ((nir_global struct vk_ir_node *)(args.bvh + ir_id_to_offset(node_id)))->aabb;
         }

         while (node_count > (range_is_root ? 1u : cluster_threshold)) {
            node_id = VK_BVH_INVALID_NODE;
            vk_aabb node_aabb = node_aabbs[load_subgroup_invocation()];
            if (load_subgroup_invocation() < node_count) {
               candidate_infos[load_subgroup_invocation()] = 0xffffffff;
               uint32_t best_candidate = 0xffffffff;
               for (uint32_t i = 1; i <= SEARCH_RADIUS; i++) {
                  int32_t index = (int32_t)load_subgroup_invocation() - (int32_t)i;

                  vk_aabb shared_bounds;
                  shared_bounds.min = op_fmin(node_aabbs[index].min, node_aabb.min);
                  shared_bounds.max = op_fmax(node_aabbs[index].max, node_aabb.max);

                  uint32_t shared_sa = (__bitcast_uint(aabb_half_surface_area(shared_bounds)) << 1u) & (~(spec_constants.subgroup_size - 1));
                  if (index >= 0) {
                     uint32_t candidate = shared_sa | index;
                     best_candidate = op_umin(best_candidate, candidate);

                     candidate = shared_sa | load_subgroup_invocation();
                     deref_atomic(&candidate_infos[index], candidate, 0, nir_atomic_op_umin);
                  }
               }

               best_candidate = op_umin(best_candidate, candidate_infos[load_subgroup_invocation()]);
               uint32_t best_index = best_candidate & (spec_constants.subgroup_size - 1);
               uint32_t other_node_id = node_ids[best_index];

               vk_aabb shared_bounds;
               shared_bounds.min = op_fmin(node_aabbs[best_index].min, node_aabb.min);
               shared_bounds.max = op_fmax(node_aabbs[best_index].max, node_aabb.max);

               /* There is always at least on pair of invocations that can be merged because there is a finite number of pairs and
                * one of them therefore has a minimum surface area. If more than two nodes have the exact same surface area, the
                * neighbor search prioritizes lower invocation indices.
                */
               bool merge = best_index < spec_constants.subgroup_size && shuffle(best_index, best_index) == (uint32_t)load_subgroup_invocation();

               node_id = node_ids[load_subgroup_invocation()];

               if (merge) {
                  if (load_subgroup_invocation() < best_index) {
                     uint32_t dst_index = deref_atomic(&args.header->ir_internal_node_count, 1, ACCESS_COHERENT, nir_atomic_op_iadd);
                     uint32_t dst_offset = args.internal_node_base + dst_index * sizeof(struct vk_ir_box_node);

                     node_aabb = shared_bounds;

                     nir_global struct vk_ir_box_node *node = (struct vk_ir_box_node *)(args.bvh + dst_offset);
                     node->base.aabb = shared_bounds;
                     node->children[0] = node_id;
                     node->children[1] = other_node_id;
                     node->bvh_offset = VK_UNKNOWN_BVH_OFFSET;
                     if (VK_TEST_BUILD_FLAG_PROPAGATE_CULL_FLAGS) {
                        node->flags = fetch_child_flags(args.bvh, node_id) & fetch_child_flags(args.bvh, other_node_id);
                     }

                     node_id = pack_ir_node_id(dst_offset, vk_ir_node_internal);
                  } else {
                     node_id = VK_BVH_INVALID_NODE;
                  }
               }
            }

            node_count = ballot_bit_count_reduce((unsigned4)ballot(node_id != VK_BVH_INVALID_NODE));
            uint32_t node_prefix_sum = ballot_bit_count_exclusive((unsigned4)ballot(node_id != VK_BVH_INVALID_NODE));
            if (node_id != VK_BVH_INVALID_NODE) {
               node_ids[node_prefix_sum] = node_id;
               node_aabbs[node_prefix_sum] = node_aabb;
            }
         }

         if (load_subgroup_invocation() < op_umin(end - start + 1, cluster_threshold)) {
            uint32_t dst_node = load_subgroup_invocation() < node_count ? node_ids[load_subgroup_invocation()] : VK_BVH_INVALID_NODE;
            if (VK_TEST_BUILD_FLAG_64BIT_KEYS) {
               ids64[start + load_subgroup_invocation()].id = dst_node;
       	    } else {
               ids32[start + load_subgroup_invocation()].id = dst_node;
       	    }
         }

         barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_AVAILABLE | NIR_MEMORY_MAKE_VISIBLE, nir_var_mem_global);
      }
   }
}
