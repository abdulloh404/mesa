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

#include "bvh_defines.h"

nir_constant struct {
   uint32_t subgroup_size;
   uint32_t bvh_bounds_offset;
   uint32_t build_flags;
   uint32_t root_flags_offset;
   uint32_t morton_sort_wg_size;
   uint32_t morton_sort_kvs_per_thread;
} spec_constants;

#define VK_USED_BUILD_FLAGS VK_LEAF_BUILD_FLAGS
#include "c_bvh_helpers.h"

void
update_instance_aabb(struct vk_aabb *instance_aabb, vk_aabb blas_aabb, mat3x4 transform)
{
    /* https://zeux.io/2010/10/17/aabb-from-obb-with-component-wise-abs */
    vec3 blas_aabb_center = (blas_aabb.max + blas_aabb.min) / 2.0f;
    vec3 blas_aabb_extent = (blas_aabb.max - blas_aabb.min) / 2.0f;

    float4 center4 = { blas_aabb_center.x, blas_aabb_center.y, blas_aabb_center.z, 1.0f };

    blas_aabb_center = mult_mat4_vec4(mat3x4_to_mat4(transform), center4).xyz;
    blas_aabb_extent = mult_mat3_vec3(mat3_abs(mat3x4_to_mat3(transform)), blas_aabb_extent);

    instance_aabb->min = op_fmin(instance_aabb->min, blas_aabb_center - blas_aabb_extent);
    instance_aabb->max = op_fmax(instance_aabb->max, blas_aabb_center + blas_aabb_extent);
}

vk_aabb
calculate_fine_instance_node_bounds(uint64_t bvh, mat3x4 transform)
{
    nir_global struct radv_accel_struct_header *header = (struct radv_accel_struct_header *)(bvh);
    bvh += header->bvh_offset;
    nir_global struct radv_bvh_box32_node *root = (struct radv_bvh_box32_node *)(bvh);

    uint32_t children[4] = root->children;

    vk_aabb aabb;
    aabb.min = (float3)INFINITY;
    aabb.max = (float3)-INFINITY;
    if (children[0] == 0xFFFFFFFFu) {
        aabb.min = (float3)NAN;
        aabb.max = (float3)NAN;
    }

    for (uint32_t child_idx = 0; child_idx < 4; ++child_idx) {
        if (children[child_idx] == 0xFFFFFFFF)
            break;
        if (id_to_type(children[child_idx]) != radv_bvh_node_box32) {
            update_instance_aabb(&aabb, root->coords[child_idx], transform);
            continue;
        }

        struct radv_bvh_box32_node node = *(nir_global struct radv_bvh_box32_node *)(bvh + id_to_offset(children[child_idx]));

        for (uint32_t grandchild_idx = 0; grandchild_idx < 4; ++grandchild_idx) {
            if (node.children[grandchild_idx] == 0xFFFFFFFFu)
                break;
            update_instance_aabb(&aabb, node.coords[grandchild_idx], transform);
        }
    }

    return aabb;
}

#define CALCULATE_FINE_INSTANCE_NODE_BOUNDS calculate_fine_instance_node_bounds

#include "leaf.h"
