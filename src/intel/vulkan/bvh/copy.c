/* Copyright © 2022 Bas Nieuwenhuizen
 * Copyright © 2024 Intel Coorporation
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

nir_push_const struct copy_args args;

// Layout of serialized data
/**************************************|
| vk_accel_struct_serialization_header |
|--------------------------------------|
| For a TLAS, all handles to the BLAS  |
| within this TLAS.                    |
| For a BLAS, nothing.                 |
|--------------------------------------|
| Driver-specific part.                |
| For Intel, this starts with          |
| anv_accel_struct_header as drawn     |
| in anv_bvh_defines.h                         |
|**************************************/

/*
 * Explanation of BLAS handles:
 * According to the spec of vkCmdCopyAccelerationStructureToMemoryKHR,
 * for a TLAS, the handles of all BLAS/instances within this TLAS are
 * tightly stored after vk_accel_struct_serialization_header, making this
 * serialized-memory a semi-opaque object. The application might be able
 * to swap/replace these handles with other handles. In fact this is what
 * dEQP-VK.ray_tracing_pipeline.acceleration_structures.header_bottom_address.*
 * is doing.
 *
 * Therefore, if the application updates the handles, we need to replace the
 * old handles in anv_instance_leaf with the new one. To access
 * anv_instance_leaf without traversing the TLAS, pointers to these
 * anv_instance_leaf are stored at instance_leaves_offset in BVH layout,
 * allowing us to know where they are in the TLAS instantly.
 *
 * Although, the fact that the application can swap/replace new handles
 * of BLAS without rebuilding the TLAS sounds a bit odd.
 */

__attribute__((__compute_entry)) void
main()
{
   unsigned3 global_invocation_id = load_global_invocation_id();
   unsigned3 num_workgroups = load_num_workgroups();

   uint32_t global_id = global_invocation_id.x;
   uint32_t lanes = num_workgroups.x * 128;
   uint32_t increment = lanes * 16;

   uint64_t copy_src_addr = (uint64_t)args.src_addr;
   uint64_t copy_dst_addr = (uint64_t)args.dst_addr;

   if (args.mode == ANV_COPY_MODE_DESERIALIZE) {
      copy_src_addr += sizeof(struct vk_accel_struct_serialization_header) +
                       ((nir_global struct vk_accel_struct_serialization_header *)args.src_addr)->instance_count * sizeof(uint64_t);
   }

   nir_global struct anv_accel_struct_header *header = (struct anv_accel_struct_header *)(copy_src_addr);

   nir_global uint64_t *instance_base = (uint64_t *)(args.src_addr + sizeof(struct vk_accel_struct_serialization_header));
   uint64_t instance_offset = header->instance_leaves_offset;

   /* We store the address of instance_leaf after bvh header */
   uint64_t instance_end = header->instance_count * sizeof(uint64_t);

   if (instance_end > 0)
      instance_end += instance_offset;

   if (args.mode == ANV_COPY_MODE_SERIALIZE) {
      copy_dst_addr += sizeof(struct vk_accel_struct_serialization_header) +
                       ((nir_global struct anv_accel_struct_header *)args.src_addr)->instance_count * sizeof(uint64_t);

      if (global_id == 0) {
         nir_global struct vk_accel_struct_serialization_header *ser_header =
            (struct vk_accel_struct_serialization_header *)args.dst_addr;
         ser_header->serialization_size = header->serialization_size;
         ser_header->deserialization_size = header->compacted_size;
         ser_header->instance_count = header->instance_count;

         for (uint32_t offset = 0; offset < VK_UUID_SIZE; offset++) {
            ser_header->driver_uuid[offset] = args.driver_uuid[offset];
         }

         for (uint32_t offset = 0; offset < VK_UUID_SIZE; offset++) {
            ser_header->accel_struct_compat[offset] = args.accel_struct_compat[offset];
         }
      }

      instance_base = (uint64_t *)(args.dst_addr + sizeof(struct vk_accel_struct_serialization_header));
   } else if (args.mode == ANV_COPY_MODE_COPY) {
      instance_end = 0;
   }

   uint64_t size = header->compacted_size;
   for (uint64_t offset = global_id * 16; offset < size; offset += increment) {
      *(nir_global unsigned4 *)(copy_dst_addr + offset) =
         *(nir_global unsigned4 *)(copy_src_addr + offset);

      /* Do the adjustment inline in the same invocation that copies the data so that we don't have
       * to synchronize.
       */
      for (int i = 0; i < 2; i++) {
         uint64_t sub_offset = offset + i * 8;

         /* Check if access to instance leave addresses are bounds. */
         if (sub_offset < instance_offset || sub_offset >= instance_end)
            continue;

         if ((sub_offset - instance_offset) % sizeof(uint64_t) != 0)
            continue;

         uint64_t idx = (sub_offset - instance_offset) / sizeof(uint64_t);
         if (args.mode == ANV_COPY_MODE_SERIALIZE) {
            /* Indirectly access the anv_instance_leaf, and store the blas_ptrs after ser_header */
            uint64_t instance_leaf_addr = *(nir_global uint64_t *)(copy_src_addr + sub_offset);
            nir_global struct anv_instance_leaf *instance_leaf = (struct anv_instance_leaf *)instance_leaf_addr;
            uint64_t blas_ptr = instance_leaf->part1.bvh_ptr;
            instance_base[idx] = blas_ptr;
         } else { /* ANV_COPY_MODE_DESERIALIZE */
            /* Indirectly access the anv_instance_leaf, and replace the bvh_ptr with the ones after ser_header */
            uint64_t instance_leaf_addr = *(nir_global uint64_t *)(copy_dst_addr + sub_offset);
            nir_global struct anv_instance_leaf *instance_leaf = (struct anv_instance_leaf *)instance_leaf_addr;
            uint64_t blas_ptr = instance_base[idx];
            instance_leaf->part1.bvh_ptr = blas_ptr;

            /* set the startNodePtr to blas_ptr + ANV_HEADER_SIZE */
            uint64_t new_startNodePtr = blas_ptr + ANV_RT_BVH_HEADER_SIZE;
#if GFX_VERx10 >= 300
            instance_leaf->part0.QW_startNodePtr = new_startNodePtr;
#else
            uint64_t mask = 0x0000fffffffffffful;
            /* clear bits and set */
            instance_leaf->part0.QW_startNodePtr =
               (instance_leaf->part0.QW_startNodePtr & ~mask) | (new_startNodePtr & mask);
#endif
         }
      }
   }
}
