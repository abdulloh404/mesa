/*
 * Copyright © 2022 Bas Nieuwenhuizen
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
   unsigned subgroup_size;
   unsigned bvh_bounds_offset;
   unsigned build_flags;
   unsigned root_flags_offset;
   unsigned morton_sort_wg_size;
   unsigned morton_sort_kvs_per_thread;
} spec_constants;

__attribute__((__workgroup_size(1024, 1, 1)));

#include "vk_bvh_defines.h"
#define VK_USED_BUILD_FLAGS VK_PLOC_BUILD_FLAGS
#define USE_GLOBAL_SYNC
#define VK_USE_PREFIX_SCAN
#define VK_WORKGROUP_SIZE PLOC_WORKGROUP_SIZE
#include "vk_bvh_helpers_c.h"

nir_push_const struct ploc_args args;

/* Relative cost of increasing the BVH depth. Deep BVHs will require more backtracking. */
#define BVH_LEVEL_COST 0.2

uint32_t
push_node(uint32_t children[2], struct vk_aabb bounds[2])
{
   uint32_t internal_node_index = deref_atomic(&args.header->ir_internal_node_count, 1, ACCESS_COHERENT, nir_atomic_op_iadd);
   uint32_t dst_offset = args.internal_node_offset + internal_node_index * sizeof(struct vk_ir_box_node);
   uint32_t dst_id = pack_ir_node_id(dst_offset, vk_ir_node_internal);

   struct vk_ir_box_node dst_node;
   dst_node.base.aabb.min = op_fmin(bounds[0].min, bounds[1].min);
   dst_node.base.aabb.max = op_fmax(bounds[0].max, bounds[1].max);
   dst_node.children = children;
   dst_node.bvh_offset = VK_UNKNOWN_BVH_OFFSET;
   if (VK_TEST_BUILD_FLAG_PROPAGATE_CULL_FLAGS)
      dst_node.flags = fetch_child_flags(args.bvh, children[0]) & fetch_child_flags(args.bvh, children[1]);

   *(nir_global struct vk_ir_box_node *)(args.bvh + dst_offset) = dst_node;

   return dst_id;
}

#define PLOC_NEIGHBOURHOOD 16
#define PLOC_OFFSET_MASK   ((1 << 5) - 1)

uint32_t
encode_neighbour_offset(float sah, uint32_t i, uint32_t j)
{
   int32_t offset = (int32_t)j - (int32_t)i;
   uint32_t encoded_offset = offset + PLOC_NEIGHBOURHOOD - (offset > 0 ? 1 : 0);
   return (__bitcast_uint(sah) & (~PLOC_OFFSET_MASK)) | encoded_offset;
}

int32_t
decode_neighbour_offset(uint32_t encoded_offset)
{
   int32_t offset = (int32_t)(encoded_offset & PLOC_OFFSET_MASK) - PLOC_NEIGHBOURHOOD;
   return offset + (offset >= 0 ? 1 : 0);
}

#define NUM_PLOC_LDS_ITEMS PLOC_WORKGROUP_SIZE + 4 * PLOC_NEIGHBOURHOOD

nir_shared struct vk_aabb shared_bounds[NUM_PLOC_LDS_ITEMS];
nir_shared uint32_t nearest_neighbour_indices[NUM_PLOC_LDS_ITEMS];

uint32_t
load_id(nir_global void *ids, uint32_t iter, uint32_t index)
{
   if (iter == 0) {
      if (VK_TEST_BUILD_FLAG_64BIT_KEYS)
         return ((nir_global struct key64_id_pair *)ids)[index].id;
      else
         return ((nir_global struct key32_id_pair *)ids)[index].id;
   } else {
      return ((nir_global uint32_t *)ids)[index];
   }
}

void
load_bounds(nir_global void *ids, uint32_t iter, uint32_t task_index, uint32_t lds_base,
            uint32_t neighbourhood_overlap, uint32_t search_bound)
{
   unsigned3 workgroup_size = load_workgroup_size();


   for (uint32_t i = task_index - 2 * neighbourhood_overlap; i < search_bound;
        i += workgroup_size.x) {
      uint32_t id = load_id(ids, iter, i);
      if (id == VK_BVH_INVALID_NODE)
         continue;

      nir_global struct vk_ir_node *node = (struct vk_ir_node *)(args.bvh + ir_id_to_offset(id));

      shared_bounds[i - lds_base] = node->aabb;
   }
}

float
combined_node_cost(uint32_t lds_base, uint32_t i, uint32_t j)
{
   struct vk_aabb combined_bounds;
   combined_bounds.min = op_fmin(shared_bounds[i - lds_base].min, shared_bounds[j - lds_base].min);
   combined_bounds.max = op_fmax(shared_bounds[i - lds_base].max, shared_bounds[j - lds_base].max);
   return aabb_half_surface_area(combined_bounds);
}

nir_shared uint32_t shared_aggregate_sum;

__attribute__((__compute_entry)) void
main()
{
   nir_global void *src_ids = args.ids_0;
   nir_global uint32_t *src_ids_u32 = (uint32_t *)src_ids;
   nir_global void *dst_ids = args.ids_1;
   nir_global uint32_t *dst_ids_u32 = (uint32_t *)dst_ids;

   unsigned3 global_invocation_id = load_global_invocation_id();

   /* We try to use LBVH for BVHs where we know there will be less than 5 leaves,
    * but sometimes all leaves might be inactive */
   if (args.header->active_leaf_count <= 2) {
      if (global_invocation_id.x == 0) {
         uint32_t internal_node_index = deref_atomic(&args.header->ir_internal_node_count, 1, ACCESS_COHERENT, nir_atomic_op_iadd);
         uint32_t dst_offset = args.internal_node_offset + internal_node_index * sizeof(struct vk_ir_box_node);
         nir_global struct vk_ir_box_node *dst_node = (struct vk_ir_box_node *)(args.bvh + dst_offset);

         vk_aabb total_bounds;
         total_bounds.min = (float3)INFINITY;
         total_bounds.max = (float3)-INFINITY;

         uint32_t i = 0;
         for (; i < args.header->active_leaf_count; i++) {
            uint32_t child_id;
            if (VK_TEST_BUILD_FLAG_64BIT_KEYS)
               child_id = ((nir_global struct key64_id_pair *)src_ids)[i].id;
            else
               child_id = ((nir_global struct key32_id_pair *)src_ids)[i].id;

            if (child_id != VK_BVH_INVALID_NODE) {
               nir_global void *node = args.bvh + ir_id_to_offset(child_id);
               nir_global struct vk_ir_node *child = (struct vk_ir_node *)node;
               vk_aabb bounds = child->aabb;

               total_bounds.min = op_fmin(total_bounds.min, bounds.min);
               total_bounds.max = op_fmax(total_bounds.max, bounds.max);
            }

            dst_node->children[i] = child_id;
         }
         for (; i < 2; i++)
            dst_node->children[i] = VK_BVH_INVALID_NODE;

         dst_node->base.aabb = total_bounds;
         dst_node->bvh_offset = VK_UNKNOWN_BVH_OFFSET;
      }
      return;
   }

   unsigned3 local_invocation_id = load_local_invocation_id();
   unsigned3 workgroup_size = load_workgroup_size();

   /* Only initialize sync_data once per workgroup. For intra-workgroup synchronization,
    * fetch_task contains a workgroup-scoped control+memory barrier.
    */
   if (load_local_invocation_index() == 0) {
      deref_atomic_swap(&args.header->sync_data.task_counts[0], 0xFFFFFFFF,
                     args.header->active_leaf_count, ACCESS_COHERENT, nir_atomic_op_cmpxchg);
      deref_atomic_swap(&args.header->sync_data.current_phase_end_counter, 0xFFFFFFFF,
                        DIV_ROUND_UP(args.header->active_leaf_count, workgroup_size.x), ACCESS_COHERENT, nir_atomic_op_cmpxchg);
   }

   nir_global struct vk_prefix_scan_partition *partitions = (struct vk_prefix_scan_partition *)(args.prefix_scan_partitions);

   uint32_t task_index = fetch_task(args.header, false);

   for (uint32_t iter = 0;; ++iter) {
      if (task_index == TASK_INDEX_INVALID)
         break;

      /* Find preferred partners and merge them */
      PHASE (args.header) {
         uint32_t current_task_count = task_count(args.header);
         uint32_t base_index = task_index - local_invocation_id.x;
         uint32_t neighbourhood_overlap = op_umin(PLOC_NEIGHBOURHOOD, base_index);
         uint32_t double_neighbourhood_overlap = op_umin(2 * PLOC_NEIGHBOURHOOD, base_index);
         /* Upper bound to where valid nearest node indices are written. */
         uint32_t write_bound =
            op_umin(current_task_count, base_index + workgroup_size.x + PLOC_NEIGHBOURHOOD);
         /* Upper bound to where valid nearest node indices are searched. */
         uint32_t search_bound =
            op_umin(current_task_count, base_index + workgroup_size.x + 2 * PLOC_NEIGHBOURHOOD);
         uint32_t lds_base = base_index - double_neighbourhood_overlap;

         load_bounds(src_ids, iter, task_index, lds_base, neighbourhood_overlap, search_bound);

         for (uint32_t i = local_invocation_id.x; i < NUM_PLOC_LDS_ITEMS; i += workgroup_size.x)
            nearest_neighbour_indices[i] = 0xFFFFFFFF;
         barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_AVAILABLE | NIR_MEMORY_MAKE_VISIBLE, nir_var_mem_shared);

         for (uint32_t i = task_index - double_neighbourhood_overlap; i < write_bound;
              i += workgroup_size.x) {
            uint32_t right_bound = op_umin(search_bound - 1 - i, PLOC_NEIGHBOURHOOD);

            uint32_t fallback_pair = i == 0 ? (i + 1) : (i - 1);
            uint32_t min_offset = encode_neighbour_offset(INFINITY, i, fallback_pair);

            for (uint32_t j = op_umax(i + 1, base_index - neighbourhood_overlap); j <= i + right_bound;
                 ++j) {

               float sah = combined_node_cost(lds_base, i, j);
               uint32_t i_encoded_offset = encode_neighbour_offset(sah, i, j);
               uint32_t j_encoded_offset = encode_neighbour_offset(sah, j, i);
               min_offset = op_umin(min_offset, i_encoded_offset);
               deref_atomic(&nearest_neighbour_indices[j - lds_base], j_encoded_offset, 0, nir_atomic_op_umin);
            }
            if (i >= base_index - neighbourhood_overlap)
               deref_atomic(&nearest_neighbour_indices[i - lds_base], min_offset, 0, nir_atomic_op_umin);
         }

         if (local_invocation_id.x == 0)
            shared_aggregate_sum = 0;
         barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_AVAILABLE | NIR_MEMORY_MAKE_VISIBLE, nir_var_mem_shared);

         for (uint32_t i = task_index - neighbourhood_overlap; i < write_bound;
              i += workgroup_size.x) {
            uint32_t left_bound = op_umin(i, PLOC_NEIGHBOURHOOD);
            uint32_t right_bound = op_umin(search_bound - 1 - i, PLOC_NEIGHBOURHOOD);
            /*
             * Workaround for a worst-case scenario in PLOC: If the combined area of
             * all nodes (in the neighbourhood) is the same, then the chosen nearest
             * neighbour is the first neighbour. However, this means that no nodes
             * except the first two will find each other as nearest neighbour. Therefore,
             * only one node is contained in each BVH level. By first testing if the immediate
             * neighbour on one side is the nearest, all immediate neighbours will be merged
             * on every step.
             */
            uint32_t preferred_pair;
            if ((i & 1) != 0)
               preferred_pair = i - op_umin(left_bound, 1);
            else
               preferred_pair = i + op_umin(right_bound, 1);

            if (preferred_pair != i) {
               uint32_t encoded_min_sah =
                  nearest_neighbour_indices[i - lds_base] & (~PLOC_OFFSET_MASK);
               float sah = combined_node_cost(lds_base, i, preferred_pair);
               uint32_t encoded_sah = __bitcast_uint(sah) & (~PLOC_OFFSET_MASK);
               uint32_t encoded_offset = encode_neighbour_offset(sah, i, preferred_pair);
               if (encoded_sah <= encoded_min_sah) {
                  nearest_neighbour_indices[i - lds_base] = encoded_offset;
               }
            }
         }
         barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_AVAILABLE | NIR_MEMORY_MAKE_VISIBLE, nir_var_mem_shared);

         bool has_valid_node = true;

         if (task_index < current_task_count) {
            uint32_t base_index = task_index - local_invocation_id.x;

            uint32_t neighbour_index =
               task_index +
               decode_neighbour_offset(nearest_neighbour_indices[task_index - lds_base]);
            uint32_t other_neighbour_index =
               neighbour_index +
               decode_neighbour_offset(nearest_neighbour_indices[neighbour_index - lds_base]);
            uint32_t id = load_id(src_ids, iter, task_index);
            if (other_neighbour_index == task_index) {
               if (task_index < neighbour_index) {
                  uint32_t neighbour_id = load_id(src_ids, iter, neighbour_index);
                  uint32_t children[2] = {id, neighbour_id};
                  vk_aabb bounds[2] = {shared_bounds[task_index - lds_base], shared_bounds[neighbour_index - lds_base]};

                  dst_ids_u32[task_index] = push_node(children, bounds);
                  dst_ids_u32[neighbour_index] = VK_BVH_INVALID_NODE;
               } else {
                  /* We still store in the other case so we don't destroy the node id needed to
                   * create the internal node */
                  has_valid_node = false;
               }
            } else {
               dst_ids_u32[task_index] = id;
            }

            /* Compact - prepare prefix scan */
            unsigned4 ballot = ballot(has_valid_node);

            uint32_t aggregate_sum = ballot_bit_count_reduce(ballot);
            if (elect())
               deref_atomic(&shared_aggregate_sum, aggregate_sum, 0, nir_atomic_op_iadd);
         }

         barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_AVAILABLE | NIR_MEMORY_MAKE_VISIBLE, nir_var_mem_shared);
         /*
          * The paper proposes initializing all partitions to an invalid state
          * and only computing aggregates afterwards. We skip that step and
          * initialize the partitions to a valid state. This also simplifies
          * the look-back, as there will never be any blocking due to invalid
          * partitions.
          */
         if (load_local_invocation_index() == 0) {
            uint32_t inclusive_sum = 0xFFFFFFFFu;
            if (task_index < workgroup_size.x)
               inclusive_sum = shared_aggregate_sum;

            partitions[task_index / workgroup_size.x].aggregate = shared_aggregate_sum;
            partitions[task_index / workgroup_size.x].inclusive_sum = inclusive_sum;
         }

         if (task_index == 0)
            set_next_task_count(args.header, task_count(args.header));
      }

      /* Compact - prefix scan and update */
      PHASE (args.header) {
         uint32_t current_task_count = task_count(args.header);

         uint32_t id = task_index < current_task_count
                          ? dst_ids_u32[task_index]
                          : VK_BVH_INVALID_NODE;
         unsigned4 ballot = ballot(id != VK_BVH_INVALID_NODE);

         uint32_t new_offset = vk_prefix_scan(ballot, partitions, task_index);
         if (task_index >= current_task_count)
            continue;

         if (id != VK_BVH_INVALID_NODE) {
            src_ids_u32[new_offset] = id;
            ++new_offset;
         }

         if (task_index == current_task_count - 1) {
            set_next_task_count(args.header, new_offset);
            if (new_offset == 1)
               args.header->sync_data.next_phase_exit_flag = 1;
         }
      }
   }
}
