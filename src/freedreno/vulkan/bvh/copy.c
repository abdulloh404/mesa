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
   uint32_t subgroup_size;
   uint32_t bvh_bounds_offset;
   uint32_t build_flags;
   uint32_t root_flags_offset;
   uint32_t morton_sort_wg_size;
   uint32_t morton_sort_kvs_per_thread;
} spec_constants;

__attribute__((__workgroup_size(128, 1, 1)));

#include "tu_bvh_defines.h"

nir_push_const struct copy_args args;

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

   if (args.mode == TU_COPY_MODE_DESERIALIZE) {
      copy_src_addr += sizeof(struct vk_accel_struct_serialization_header) +
                       ((nir_global struct vk_accel_struct_serialization_header *)args.src_addr)->instance_count * sizeof(uint64_t);
   }

   nir_global struct tu_accel_struct_header *header = (struct tu_accel_struct_header *)copy_src_addr;

   nir_global uint64_t *instance_base = (uint64_t *)(args.src_addr + sizeof(struct vk_accel_struct_serialization_header));
   uint64_t instance_offset = sizeof(struct tu_accel_struct_header);
   uint64_t instance_end = header->instance_count * sizeof(struct tu_instance_descriptor);
   if (instance_end > 0)
      instance_end += instance_offset;

   if (args.mode == TU_COPY_MODE_SERIALIZE) {
      copy_dst_addr += sizeof(struct vk_accel_struct_serialization_header) +
                       ((nir_global struct tu_accel_struct_header *)args.src_addr)->instance_count * sizeof(uint64_t);

      if (global_id == 0) {
         nir_global struct vk_accel_struct_serialization_header *ser_header =
            (struct vk_accel_struct_serialization_header *)(args.dst_addr);
         ser_header->serialization_size = header->serialization_size;
         ser_header->deserialization_size = header->compacted_size;
         ser_header->instance_count = header->instance_count;
      }

      instance_base = (uint64_t *)(args.dst_addr + sizeof(struct vk_accel_struct_serialization_header));
   } else if (args.mode == TU_COPY_MODE_COPY) {
      instance_end = 0;
   }

   uint64_t size = header->compacted_size;
   for (uint64_t offset = global_id * 16; offset < size; offset += increment) {
      *(nir_global unsigned4 *)(copy_dst_addr + offset) =
         *(nir_global unsigned4 *)(copy_src_addr + offset);

      /* Do the adjustment inline in the same invocation that copies the data so that we don't have
       * to synchronize. */
      if (offset < instance_end && offset >= instance_offset &&
          (offset - instance_offset) % sizeof(struct tu_instance_descriptor) == 0) {
         uint64_t idx = (offset - instance_offset) / sizeof(struct tu_instance_descriptor);
         nir_global struct tu_instance_descriptor *descriptor = (struct tu_instance_descriptor *)(copy_src_addr + offset);

         uint32_t bvh_offset = descriptor->bvh_offset;
         if (args.mode == TU_COPY_MODE_SERIALIZE) {
            instance_base[idx] = descriptor->bvh_ptr - bvh_offset;
         } else { /* TU_COPY_MODE_DESERIALIZE */
            uint64_t blas_addr = instance_base[idx];
            descriptor->bvh_ptr = blas_addr + bvh_offset;
         }
      }
   }
}
