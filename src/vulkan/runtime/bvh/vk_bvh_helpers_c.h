/*
 * Copyright © 2022 Konstantin Seurer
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

#ifndef VK_BVH_BUILD_HELPERS_H
#define VK_BVH_BUILD_HELPERS_H

#include "vk_bvh_defines.h"
#include "util/u_math.h"

/* This is meaningless since ctn sources never get compiled to the host, but this
 * makes the usual C static analyzers less confused when looking at ctn-compiled
 * shaders.
 */
#ifndef C_TO_NIR

#define nir_global
#define nir_temp

#define nir_shared extern
#define nir_push_const extern
#define nir_constant extern

#endif

#ifndef VK_USED_BUILD_FLAGS
#error "VK_USED_BUILD_FLAGS needs to be set to use helpers"
#endif

float
from_emulated_float(int32_t bits)
{
   return __bitcast_float(bits < 0 ? -2147483648 - bits : bits);
}

uint32_t
ir_id_to_offset(uint32_t id)
{
   return id & (~3u);
}

uint32_t
ir_id_to_type(uint32_t id)
{
   return id & 3u;
}

uint32_t
pack_ir_node_id(uint32_t offset, uint32_t type)
{
   return offset | type;
}

float
aabb_half_surface_area(struct vk_aabb aabb)
{
   float3 diagonal = aabb.max - aabb.min;
   return diagonal.x * diagonal.y + diagonal.y * diagonal.z + diagonal.x * diagonal.z;
}

/* Just a wrapper for 3 uints. */
struct triangle_indices {
   uint32_t index[3];
};

struct triangle_indices
load_indices(void *indices, uint32_t index_format, uint32_t global_id)
{
   struct triangle_indices result;

   uint32_t index_base = global_id * 3;

   switch (index_format) {
   case VK_INDEX_TYPE_UINT16: {
      result.index[0] = ((nir_global uint16_t *)indices)[index_base + 0];
      result.index[1] = ((nir_global uint16_t *)indices)[index_base + 1];
      result.index[2] = ((nir_global uint16_t *)indices)[index_base + 2];
      break;
   }
   case VK_INDEX_TYPE_UINT32: {
      result.index[0] = ((nir_global uint32_t *)indices)[index_base + 0];
      result.index[1] = ((nir_global uint32_t *)indices)[index_base + 1];
      result.index[2] = ((nir_global uint32_t *)indices)[index_base + 2];
      break;
   }
   case VK_INDEX_TYPE_NONE_KHR: {
      result.index[0] = index_base + 0;
      result.index[1] = index_base + 1;
      result.index[2] = index_base + 2;
      break;
   }
   case VK_INDEX_TYPE_UINT8_EXT: {
      result.index[0] = ((nir_global uint8_t *)indices)[index_base + 0];
      result.index[1] = ((nir_global uint8_t *)indices)[index_base + 1];
      result.index[2] = ((nir_global uint8_t *)indices)[index_base + 2];
      break;
   }
   }

   return result;
}

/* Just a wrapper for 3 vec4s. */
struct triangle_vertices {
   vec4 vertex[3];
};

struct triangle_vertices
load_vertices(void *vertices, triangle_indices indices, uint32_t vertex_format, uint32_t stride)
{
   struct triangle_vertices result;

   for (uint32_t i = 0; i < 3; i++) {
      nir_global void *vertex_ptr = (void *)(vertices + indices.index[i] * stride);
      float4 vertex = { 0.0f, 0.0f, 0.0f, 1.0f };

      switch (vertex_format) {
      case VK_FORMAT_R32G32_SFLOAT:
         vertex[0] = ((nir_global float *)vertex_ptr)[0];
         vertex[1] = ((nir_global float *)vertex_ptr)[1];
         break;
      case VK_FORMAT_R32G32B32_SFLOAT:
      case VK_FORMAT_R32G32B32A32_SFLOAT:
         vertex[0] = ((nir_global float *)vertex_ptr)[0];
         vertex[1] = ((nir_global float *)vertex_ptr)[1];
         vertex[2] = ((nir_global float *)vertex_ptr)[2];
         break;
      case VK_FORMAT_R16G16_SFLOAT:
         vertex[0] = ((nir_global half *)vertex_ptr)[0];
         vertex[1] = ((nir_global half *)vertex_ptr)[1];
         break;
      case VK_FORMAT_R16G16B16_SFLOAT:
      case VK_FORMAT_R16G16B16A16_SFLOAT:
         vertex[0] = ((nir_global half *)vertex_ptr)[0];
         vertex[1] = ((nir_global half *)vertex_ptr)[1];
         vertex[2] = ((nir_global half *)vertex_ptr)[2];
         break;
      case VK_FORMAT_R16G16_SNORM:
         vertex[0] = op_fmax(-1.0f, (float)((nir_global int16_t *)vertex_ptr)[0] / (float)0x7FFF);
         vertex[1] = op_fmax(-1.0f, (float)((nir_global int16_t *)vertex_ptr)[1] / (float)0x7FFF);
         break;
      case VK_FORMAT_R16G16B16A16_SNORM:
         vertex[0] = op_fmax(-1.0f, (float)((nir_global int16_t *)vertex_ptr)[0] / (float)0x7FFF);
         vertex[1] = op_fmax(-1.0f, (float)((nir_global int16_t *)vertex_ptr)[1] / (float)0x7FFF);
         vertex[2] = op_fmax(-1.0f, (float)((nir_global int16_t *)vertex_ptr)[2] / (float)0x7FFF);
         break;
      case VK_FORMAT_R8G8_SNORM:
         vertex[0] = op_fmax(-1.0f, (float)((nir_global int8_t *)vertex_ptr)[0] / (float)0x7F);
         vertex[1] = op_fmax(-1.0f, (float)((nir_global int8_t *)vertex_ptr)[1] / (float)0x7F);
         break;
      case VK_FORMAT_R8G8B8A8_SNORM:
         vertex[0] = op_fmax(-1.0f, (float)((nir_global int8_t *)vertex_ptr)[0] / (float)0x7F);
         vertex[1] = op_fmax(-1.0f, (float)((nir_global int8_t *)vertex_ptr)[1] / (float)0x7F);
         vertex[2] = op_fmax(-1.0f, (float)((nir_global int8_t *)vertex_ptr)[2] / (float)0x7F);
         break;
      case VK_FORMAT_R16G16_UNORM:
         vertex[0] = (float)((nir_global uint16_t *)vertex_ptr)[0] / (float)0xFFFF;
         vertex[1] = (float)((nir_global uint16_t *)vertex_ptr)[1] / (float)0xFFFF;
         break;
      case VK_FORMAT_R16G16B16A16_UNORM:
         vertex[0] = (float)((nir_global uint16_t *)vertex_ptr)[0] / (float)0xFFFF;
         vertex[1] = (float)((nir_global uint16_t *)vertex_ptr)[1] / (float)0xFFFF;
         vertex[2] = (float)((nir_global uint16_t *)vertex_ptr)[2] / (float)0xFFFF;
         break;
      case VK_FORMAT_R8G8_UNORM:
         vertex[0] = (float)((nir_global uint8_t *)vertex_ptr)[0] / (float)0xFF;
         vertex[1] = (float)((nir_global uint8_t *)vertex_ptr)[1] / (float)0xFF;
         break;
      case VK_FORMAT_R8G8B8A8_UNORM:
         vertex[0] = (float)((nir_global uint8_t *)vertex_ptr)[0] / (float)0xFF;
         vertex[1] = (float)((nir_global uint8_t *)vertex_ptr)[1] / (float)0xFF;
         vertex[2] = (float)((nir_global uint8_t *)vertex_ptr)[2] / (float)0xFF;
         break;
      case VK_FORMAT_A2B10G10R10_UNORM_PACK32: {
         uint32_t data = *(nir_global uint32_t *)vertex_ptr;
         vertex[0] = (float)(data & 0x3FF) / (float)0x3FF;
         vertex[1] = (float)((data >> 10) & 0x3FF) / (float)0x3FF;
         vertex[2] = (float)((data >> 20) & 0x3FF) / (float)0x3FF;
         break;
      }
      }

      result.vertex[i] = vertex;
   }

   return result;
}

/* Fetch the flags of child nodes used to determine whether all/no children are opaque. */
uint32_t fetch_child_flags(void *bvh, uint32_t node_ptr)
{
   nir_global void *node = bvh + ir_id_to_offset(node_ptr);
   switch (ir_id_to_type(node_ptr)) {
   case vk_ir_node_triangle:
      return (((nir_global struct vk_ir_triangle_node *)node)->geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0
               ? VK_BVH_BOX_FLAG_ONLY_OPAQUE
               : VK_BVH_BOX_FLAG_NO_OPAQUE;
   case vk_ir_node_internal:
      return ((nir_global struct vk_ir_box_node *)node)->flags;
   case vk_ir_node_instance:
      return ((nir_global struct vk_ir_instance_node *)node)->root_flags;
   case vk_ir_node_aabb:
      return (((nir_global struct vk_ir_aabb_node *)node)->geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0
             ? VK_BVH_BOX_FLAG_ONLY_OPAQUE
             : VK_BVH_BOX_FLAG_NO_OPAQUE;
   default:
      return 0;
   }
}

#ifdef USE_GLOBAL_SYNC

/* There might be more invocations available than tasks to do.
 * In that case, the fetched task index is greater than the
 * counter offset for the next phase. To avoid out-of-bounds
 * accessing, phases will be skipped until the task index is
 * is in-bounds again. */
uint32_t num_tasks_to_skip = 0;
uint32_t phase_index = 0;
bool should_skip = false;
nir_shared uint32_t global_task_index;

nir_shared uint32_t shared_phase_index;

uint32_t
task_count(nir_global struct vk_ir_header *header)
{
   uint32_t phase_index = header->sync_data.phase_index;
   return header->sync_data.task_counts[phase_index & 1];
}

/* Sets the task count for the next phase. */
void
set_next_task_count(nir_global struct vk_ir_header *header, uint32_t new_count)
{
   uint32_t phase_index = header->sync_data.phase_index;
   header->sync_data.task_counts[(phase_index + 1) & 1] = new_count;
}

/*
 * This function has two main objectives:
 * Firstly, it partitions pending work among free invocations.
 * Secondly, it guarantees global synchronization between different phases.
 *
 * After every call to fetch_task, a new task index is returned.
 * fetch_task will also set num_tasks_to_skip. Use should_execute_phase
 * to determine if the current phase should be executed or skipped.
 *
 * Since tasks are assigned per-workgroup, there is a possibility of the task index being
 * greater than the total task count.
 */
uint32_t
fetch_task(nir_global struct vk_ir_header *header, bool did_work)
{
   /* Perform a memory + control barrier for all buffer writes for the entire workgroup.
    * This guarantees that once the workgroup leaves the PHASE loop, all invocations have finished
    * and their results are written to memory. */
   unsigned3 work_group_size = load_workgroup_size();

   barrier(SCOPE_WORKGROUP, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
           nir_var_mem_global);
   if ((uint32_t)load_local_invocation_index() == 0) {
      if (did_work)
         deref_atomic(&header->sync_data.task_done_counter, 1, ACCESS_COHERENT, nir_atomic_op_iadd);
      global_task_index = deref_atomic(&header->sync_data.task_started_counter, 1, ACCESS_COHERENT, nir_atomic_op_iadd);

      do {
         /* Perform a memory barrier to refresh the current phase's end counter, in case
          * another workgroup changed it. */
         barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
                 nir_var_mem_global);

         /* The first invocation of the first workgroup in a new phase is responsible to initiate the
          * switch to a new phase. It is only possible to switch to a new phase if all tasks of the
          * previous phase have been completed. Switching to a new phase and incrementing the phase
          * end counter in turn notifies all invocations for that phase that it is safe to execute.
          */
         if (global_task_index == header->sync_data.current_phase_end_counter &&
             header->sync_data.task_done_counter == header->sync_data.current_phase_end_counter) {
            if (header->sync_data.next_phase_exit_flag != 0) {
               header->sync_data.phase_index = TASK_INDEX_INVALID;
               barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
                       nir_var_mem_global);
            } else {
               deref_atomic(&header->sync_data.phase_index, 1, ACCESS_COHERENT, nir_atomic_op_iadd);
               header->sync_data.current_phase_start_counter = header->sync_data.current_phase_end_counter;
               /* Ensure the changes to the phase index and start/end counter are visible for other
                * workgroup waiting in the loop. */
               barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
                       nir_var_mem_global);
               deref_atomic(&header->sync_data.current_phase_end_counter,
                         DIV_ROUND_UP(task_count(header), work_group_size.x), ACCESS_COHERENT, nir_atomic_op_iadd);
            }
            break;
         }

         /* If other invocations have finished all nodes, break out; there is no work to do */
         if (header->sync_data.phase_index == TASK_INDEX_INVALID) {
            break;
         }
      } while (global_task_index >= header->sync_data.current_phase_end_counter);

      shared_phase_index = header->sync_data.phase_index;
   }

   barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
           nir_var_mem_shared);

   num_tasks_to_skip = shared_phase_index - phase_index;

   unsigned3 local_invocation_id = load_local_invocation_id();

   uint32_t local_task_index = global_task_index - header->sync_data.current_phase_start_counter;

   barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
            nir_var_mem_shared);

   if (header->sync_data.phase_index == TASK_INDEX_INVALID)
      return TASK_INDEX_INVALID;

   return local_task_index * work_group_size.x + local_invocation_id.x;
}

bool
should_execute_phase()
{
   if (num_tasks_to_skip > 0) {
      /* Skip to next phase. */
      ++phase_index;
      --num_tasks_to_skip;
      return false;
   }
   return true;
}

#define PHASE(header)                                                                                                  \
   for (; task_index != TASK_INDEX_INVALID && should_execute_phase(); task_index = fetch_task(header, true))
#endif

#ifdef VK_WORKGROUP_SIZE
#define VK_SUBGROUPS_PER_WORKGROUPS (DIV_ROUND_UP(VK_WORKGROUP_SIZE, spec_constants.subgroup_size))
#endif

#ifdef VK_USE_PREFIX_SCAN

nir_shared uint32_t exclusive_prefix_sum;
nir_shared uint32_t aggregate_sums[VK_SUBGROUPS_PER_WORKGROUPS];
nir_shared uint32_t aggregate_sums2[VK_SUBGROUPS_PER_WORKGROUPS];

/*
 * Global prefix scan over all workgroups to find out the index of the collapsed node to write.
 * See https://research.nvidia.com/sites/default/files/publications/nvr-2016-002.pdf
 * One partition = one workgroup in this case.
 */
uint32_t
vk_prefix_scan(unsigned4 ballot, nir_global struct vk_prefix_scan_partition *partitions, uint32_t index)
{
   if ((uint32_t)load_local_invocation_index() == 0) {
      exclusive_prefix_sum = 0;
      if (index >= VK_WORKGROUP_SIZE) {
         nir_global struct vk_prefix_scan_partition *current_partition = &partitions[index / VK_WORKGROUP_SIZE];
         nir_global struct vk_prefix_scan_partition *previous_partition = &partitions[index / VK_WORKGROUP_SIZE - 1];

         while (true) {
            /* See if this previous workgroup already set their inclusive sum */
            barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQUIRE | NIR_MEMORY_MAKE_VISIBLE, nir_var_mem_global);
            if (previous_partition->inclusive_sum != 0xFFFFFFFF) {
               deref_atomic(&exclusive_prefix_sum, previous_partition->inclusive_sum, 0, nir_atomic_op_iadd);
               break;
            } else {
               deref_atomic(&exclusive_prefix_sum, previous_partition->aggregate, 0, nir_atomic_op_iadd);
               previous_partition -= 1;
            }
         }
         /* Set the inclusive sum for the next workgroups */
         barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_RELEASE | NIR_MEMORY_MAKE_AVAILABLE, nir_var_mem_global);
         store_deref(&current_partition->inclusive_sum, current_partition->aggregate + exclusive_prefix_sum, 0x1, ACCESS_ATOMIC);
      }
   }

   if (elect())
      aggregate_sums[load_subgroup_id()] = ballot_bit_count_reduce(ballot);
   barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
           nir_var_mem_shared);

   unsigned3 local_invocation_id = load_local_invocation_id();

   if (VK_SUBGROUPS_PER_WORKGROUPS <= spec_constants.subgroup_size) {
      if (local_invocation_id.x < VK_SUBGROUPS_PER_WORKGROUPS) {
         aggregate_sums[local_invocation_id.x] =
            exclusive_prefix_sum + exclusive_scan(aggregate_sums[local_invocation_id.x], nir_op_iadd);
      }
   } else {
      /* If the length of aggregate_sums[] is larger than SUBGROUP_SIZE,
       * the prefix scan can't be done simply by subgroupExclusiveAdd.
       */
      if (local_invocation_id.x < VK_SUBGROUPS_PER_WORKGROUPS)
         aggregate_sums2[local_invocation_id.x] = aggregate_sums[local_invocation_id.x];
      barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
              nir_var_mem_shared);

      /* Hillis Steele inclusive scan on aggregate_sums2 */
      for (uint32_t stride = 1; stride < VK_SUBGROUPS_PER_WORKGROUPS; stride *= 2) {
         uint32_t value = 0;
         if (local_invocation_id.x >= stride && local_invocation_id.x < VK_SUBGROUPS_PER_WORKGROUPS)
            value = aggregate_sums2[local_invocation_id.x - stride];
         barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
                 nir_var_mem_shared);
         if (local_invocation_id.x < VK_SUBGROUPS_PER_WORKGROUPS)
            aggregate_sums2[local_invocation_id.x] += value;
         barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
                 nir_var_mem_shared);
      }

      /* Adapt to exclusive and add the prefix_sum from previous workgroups */
      if (local_invocation_id.x < VK_SUBGROUPS_PER_WORKGROUPS) {
         if (local_invocation_id.x == 0)
            aggregate_sums[local_invocation_id.x] = exclusive_prefix_sum;
         else
            aggregate_sums[local_invocation_id.x] = exclusive_prefix_sum + aggregate_sums2[local_invocation_id.x - 1];
      }
   }
   barrier(SCOPE_WORKGROUP, SCOPE_WORKGROUP, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
           nir_var_mem_shared);

   return aggregate_sums[load_subgroup_id()] + ballot_bit_count_exclusive(ballot);
}

#endif

#if ((VK_USED_BUILD_FLAGS & VK_BUILD_FLAG_ALWAYS_ACTIVE) != 0)
#define VK_TEST_BUILD_FLAG_ALWAYS_ACTIVE ((spec_constants.build_flags & VK_BUILD_FLAG_ALWAYS_ACTIVE) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS) != 0)
#define VK_TEST_BUILD_FLAG_PROPAGATE_CULL_FLAGS ((spec_constants.build_flags & VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & VK_BUILD_FLAG_64BIT_KEYS) != 0)
#define VK_TEST_BUILD_FLAG_64BIT_KEYS ((spec_constants.build_flags & VK_BUILD_FLAG_64BIT_KEYS) != 0)
#endif

struct vk_ir_triangle_node_quad *
vk_ir_triangle_node_get_quad_ref(struct vk_ir_triangle_node *node)
{
   return (nir_global struct vk_ir_triangle_node_quad *)(((uint64_t)node) + sizeof(struct vk_ir_triangle_node));
}

#if ((VK_USED_BUILD_FLAGS & VK_BUILD_FLAG_HAS_QUADS) != 0)
#define VK_TEST_BUILD_FLAG_HAS_QUADS ((spec_constants.build_flags & VK_BUILD_FLAG_HAS_QUADS) != 0)

struct vk_ir_triangle_node_quad
vk_ir_triangle_node_get_quad(nir_global struct vk_ir_triangle_node *node)
{
   struct vk_ir_triangle_node_quad quad;
   if (VK_TEST_BUILD_FLAG_HAS_QUADS)
      quad = *vk_ir_triangle_node_get_quad_ref(node);
   return quad;
}

uint32_t
vk_ir_node_size(uint32_t geometry_type)
{
   uint32_t size = 0;
   if (geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR) {
      size = (uint32_t)sizeof(struct vk_ir_triangle_node);
      if (VK_TEST_BUILD_FLAG_HAS_QUADS)
         size += (uint32_t)sizeof(struct vk_ir_triangle_node_quad);
   } else if (geometry_type == VK_GEOMETRY_TYPE_AABBS_KHR) {
      size = (uint32_t)sizeof(struct vk_ir_aabb_node);
   } else {
      size = (uint32_t)sizeof(struct vk_ir_instance_node);
   }
   return size;
}
#endif

#endif
