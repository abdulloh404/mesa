/*
 * Copyright © 2022 Natalie Vock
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
#define VK_USED_BUILD_FLAGS (VK_BUILD_FLAG_HAS_QUADS)
#include "vk_bvh_helpers_c.h"

nir_push_const struct encode_args args;

void
set_parent(uint32_t child, uint32_t parent)
{
   nir_global uint32_t *addr = (uint32_t *) (args.output_bvh - child * 4 - 4);
   *addr = parent;
}

/* This encoder struct is designed to encode a compressed node without keeping
 * all the data live at once, making sure register pressure isn't too high.
 */

struct tu_encoder {
   uint32_t cur_value;
   uint32_t word_offset;
   uint32_t bit_offset;
   nir_global struct tu_compressed_node *node;
};

void
encode_init(struct tu_encoder *encoder, nir_global struct tu_compressed_node *node)
{
   encoder->cur_value = 0;
   encoder->word_offset = 0;
   encoder->bit_offset = 0;
   encoder->node = node;
}

void
encode(struct tu_encoder *encoder, uint32_t val, uint32_t bits)
{
   encoder->cur_value |= val << encoder->bit_offset;
   if (encoder->bit_offset + bits >= 32) {
      encoder->node->data[encoder->word_offset] = encoder->cur_value;
      encoder->cur_value = val >> (32 - encoder->bit_offset);
      encoder->word_offset++;
      encoder->bit_offset = encoder->bit_offset + bits - 32;
   } else {
      encoder->bit_offset += bits;
   }
}

void
encode_skip(struct tu_encoder *encoder, uint32_t bits)
{
   if (encoder->bit_offset + bits >= 32) {
      encoder->node->data[encoder->word_offset] = encoder->cur_value;
      encoder->word_offset++;
      encoder->bit_offset = encoder->bit_offset + bits - 32;
   } else {
      encoder->bit_offset += bits;
   }
}

void
encode_finalize(struct tu_encoder *encoder)
{
   encoder->node->data[encoder->word_offset] = encoder->cur_value;
}

void
encode_leaf_node(uint32_t type,
                 nir_global void *src_node,
                 nir_global void *dst_node,
                 nir_global struct tu_instance_descriptor *dst_instances,
                 nir_global tu_accel_struct_header *dst_header)
{
   float coords[3][3];
   uint32_t id;
   uint32_t geometry_id;
   uint32_t type_flags = TU_NODE_TYPE_LEAF;

   switch (type) {
   case vk_ir_node_triangle: {
      struct vk_ir_triangle_node src = *(nir_global struct vk_ir_triangle_node *) src_node;

      coords = src.coords;
      uint32_t geometry_id_and_flags = src.geometry_id_and_flags;
      if ((geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0) {
         deref_atomic(&dst_header->instance_flags, ~TU_INSTANCE_ALL_NONOPAQUE, ACCESS_COHERENT, nir_atomic_op_iand);
      } else {
         type_flags |= TU_NODE_TYPE_NONOPAQUE;
         deref_atomic(&dst_header->instance_flags, ~TU_INSTANCE_ALL_OPAQUE, ACCESS_COHERENT, nir_atomic_op_iand);
      }
      geometry_id = geometry_id_and_flags & 0xffffff;
      id = src.triangle_id;
      break;
   }
   case vk_ir_node_aabb: {
      struct vk_ir_aabb_node src = *(nir_global struct vk_ir_aabb_node *) src_node;
      struct vk_aabb aabb = src.base.aabb;
      coords[0][0] = aabb.min[0];
      coords[0][1] = aabb.min[1];
      coords[0][2] = aabb.min[2];
      coords[1][0] = aabb.max[0];
      coords[1][1] = aabb.max[1];
      coords[1][2] = aabb.max[2];

      type_flags |= TU_NODE_TYPE_AABB;

      if ((src.geometry_id_and_flags & VK_GEOMETRY_OPAQUE) != 0) {
         deref_atomic(&dst_header->instance_flags, ~TU_INSTANCE_ALL_NONOPAQUE, ACCESS_COHERENT, nir_atomic_op_iand);
      } else {
         type_flags |= TU_NODE_TYPE_NONOPAQUE;
         deref_atomic(&dst_header->instance_flags, ~TU_INSTANCE_ALL_OPAQUE, ACCESS_COHERENT, nir_atomic_op_iand);
      }
      geometry_id = src.geometry_id_and_flags & 0xffffff;
      id = src.primitive_id;
      break;
   }
   case vk_ir_node_instance: {
      struct vk_ir_instance_node src = *(nir_global struct vk_ir_instance_node *) src_node;

      id = src.instance_id;
      geometry_id = 0;
      nir_global struct tu_instance_descriptor *dst_instance = &dst_instances[id];

      nir_global struct tu_accel_struct_header *blas_header = (struct tu_accel_struct_header *) (src.base_ptr);
      uint64_t bvh_ptr = blas_header->bvh_ptr;
      uint32_t bvh_offset = (uint32_t) (bvh_ptr - src.base_ptr);

      uint32_t sbt_offset_and_flags = src.sbt_offset_and_flags;
      uint32_t custom_instance_and_mask = src.custom_instance_and_mask;
      dst_instance->bvh_ptr = bvh_ptr;
      dst_instance->custom_instance_index = custom_instance_and_mask & 0xffffffu;
      dst_instance->sbt_offset_and_flags = sbt_offset_and_flags;
      dst_instance->bvh_offset = bvh_offset;

      mat4 transform = mat3x4_to_mat4(src.otw_matrix);

      mat4 inv_transform = transpose_mat4(invert_mat4(transpose_mat4(transform)));
      dst_instance->wto_matrix = mat4_to_mat3x4(inv_transform);
      dst_instance->otw_matrix = mat4_to_mat3x4(transform);

      vk_aabb aabb = src.base.aabb;
      coords[0][0] = aabb.min[0];
      coords[0][1] = aabb.min[1];
      coords[0][2] = aabb.min[2];
      coords[1][0] = aabb.max[0];
      coords[1][1] = aabb.max[1];
      coords[1][2] = aabb.max[2];

      type_flags |= TU_NODE_TYPE_TLAS;

      uint32_t instance_flags = blas_header->instance_flags;

      /* Apply VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR and
       * VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR to correct the
       * ALL_OPAQUE/ALL_NONOPAQUE flags.
       */
      if (((sbt_offset_and_flags >> 24) &
           (VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR | VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR)) != 0) {
         instance_flags &= ~(VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR | VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR);
         instance_flags |= (sbt_offset_and_flags >> 24) &
                           (VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR | VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR);
      }
      uint32_t cull_mask_and_flags = ((custom_instance_and_mask >> 16) & 0xff00) | instance_flags;

      coords[2][0] = __bitcast_float(cull_mask_and_flags);
      break;
   }
   }

   nir_global struct tu_leaf_node *dst = (struct tu_leaf_node *) (dst_node);
   dst->coords = coords;
   dst->id = id;
   dst->geometry_id = geometry_id;
   dst->type_flags = type_flags;
}

/* Truncate to bfloat16 while rounding down. bfloat16 is used to store the bases.
 */

unsigned short3
to_bfloat_round_down(float3 coord)
{
   unsigned3 icoord = __bitcast_uint(coord);
   bool3 negative = (icoord & 0x80000000) != 0;
   unsigned short3 ret = {
      (unsigned short) (negative.x ? (icoord.x + 0xffff) >> 16 : icoord.x >> 16),
      (unsigned short) (negative.y ? (icoord.y + 0xffff) >> 16 : icoord.y >> 16),
      (unsigned short) (negative.z ? (icoord.z + 0xffff) >> 16 : icoord.z >> 16),
   };
   return ret;
}

/* Approximate subtraction while rounding up. Return a result greater than or
 * equal to the infinitely-precise result. This just uses the native
 * subtraction and then shifts one ULP towards infinity. Because the result is
 * further rounded, it should usually be good enough while being faster than
 * emulated floating-point math.
 *
 * We assume here that the result is always nonnegative, because it's only used
 * to subtract away the base.
 */

vec3
subtract_round_up_approx(vec3 a, vec3 b)
{
   vec3 f = a - b;
   unsigned3 i = __bitcast_uint(f);

   i++;

   /* Handle infinity/zero special cases */
   bool3 inf_or_zero = (f == INFINITY) || (f == -INFINITY) || (f == 0.0f);
   i = {
      inf_or_zero.x ? __bitcast_uint(f.x) : i.x,
      inf_or_zero.y ? __bitcast_uint(f.y) : i.y,
      inf_or_zero.z ? __bitcast_uint(f.z) : i.z,
   };

   return __bitcast_float(i);
}

vec3
subtract_round_down_approx(vec3 a, vec3 b)
{
   vec3 f = a - b;
   unsigned3 i = __bitcast_uint(f);

   i--;

   /* Handle infinity/zero special cases */
   bool3 inf_or_zero = (f == INFINITY) || (f == -INFINITY) || (f == 0.0f);
   i = {
      inf_or_zero.x ? __bitcast_uint(f.x) : i.x,
      inf_or_zero.y ? __bitcast_uint(f.y) : i.y,
      inf_or_zero.z ? __bitcast_uint(f.z) : i.z,
   };

   return __bitcast_float(i);
}

void
encode_internal_node(uint32_t children[8],
                     uint32_t children_offset,
                     uint32_t child_count,
                     vec3 min_offset,
                     vec3 max_offset,
                     uint32_t bvh_offset)
{
   nir_global struct tu_internal_node *dst_node =
      (struct tu_internal_node *) (args.output_bvh + sizeof(struct tu_internal_node) * bvh_offset);

   dst_node->id = children_offset;

   unsigned short3 base_bfloat = to_bfloat_round_down(min_offset);
   vec3 base_float = __bitcast_float((unsigned3) base_bfloat << 16);
   dst_node->bases[0] = base_bfloat.x;
   dst_node->bases[1] = base_bfloat.y;
   dst_node->bases[2] = base_bfloat.z;

   vec3 children_max = subtract_round_up_approx(max_offset, base_float);

   /* The largest child offset will be encoded in 8 bits, including the
    * explicit leading 1. We need to downcast to this precision while rounding
    * up to catch cases where the exponent is increased by rounding up, then
    * extract the exponent. Because children_max is always nonnegative, we can
    * do the downcast with "(floatBitsToUint(children_max) + 0xffff) >> 16",
    * and then we further shift to get the rounded exponent.
    */
   unsigned short3 exponents = (unsigned short3)((__bitcast_uint(children_max) + 0xffff) >> 23);
   unsigned char3 exponents_u8 = (unsigned char3) exponents;
   dst_node->exponents[0] = exponents_u8.x;
   dst_node->exponents[1] = exponents_u8.y;
   dst_node->exponents[2] = exponents_u8.z;

   for (uint32_t i = 0; i < child_count; i++) {
      uint32_t offset = ir_id_to_offset(children[i]);

      vk_aabb child_aabb = ((nir_global struct vk_ir_node *) (args.intermediate_bvh + offset))->aabb;

      /* Note: because we subtract from the minimum, we should never have a
       * negative value here.
       */
      vec3 child_min = subtract_round_down_approx(child_aabb.min, base_float);
      vec3 child_max = subtract_round_up_approx(child_aabb.max, base_float);

      unsigned short3 child_min_exponents = (unsigned short3)(__bitcast_uint(child_min) >> 23);
      unsigned short3 child_max_exponents = (unsigned short3)(__bitcast_uint(child_max) >> 23);

      unsigned short3 child_min_shift = 16 + exponents - child_min_exponents;
      /* Divide the mantissa by 2**child_min_shift, rounding down */
      unsigned char3 child_min_mantissas = (unsigned char3)(op_frexp_sig(child_min) >> child_min_shift);
      bool3 shift_oob = child_min_shift >= (unsigned short) 32;
      child_min_mantissas = {
         shift_oob.x ? (unsigned char) 0 : child_min_mantissas.x,
         shift_oob.y ? (unsigned char) 0 : child_min_mantissas.y,
         shift_oob.z ? (unsigned char) 0 : child_min_mantissas.z,
      };

      unsigned short3 child_max_shift = 16 + exponents - child_max_exponents;
      /* Divide the mantissa by 2**child_max_shift, rounding up */
      unsigned char3 child_max_mantissas =
         (unsigned char3)((op_frexp_sig(child_max) + ((1u << child_max_shift) - 1)) >> child_max_shift);
      shift_oob = child_max_shift >= (unsigned short) 32;
      child_max_mantissas = {
         shift_oob.x ? (uint8_t) (op_frexp_sig(child_max).x != 0) : child_max_mantissas.x,
         shift_oob.y ? (uint8_t) (op_frexp_sig(child_max).y != 0) : child_max_mantissas.y,
         shift_oob.z ? (uint8_t) (op_frexp_sig(child_max).z != 0) : child_max_mantissas.z,
      };

      dst_node->mantissas[i][0][0] = child_min_mantissas.x;
      dst_node->mantissas[i][0][1] = child_min_mantissas.y;
      dst_node->mantissas[i][0][2] = child_min_mantissas.z;
      dst_node->mantissas[i][1][0] = child_max_mantissas.x;
      dst_node->mantissas[i][1][1] = child_max_mantissas.y;
      dst_node->mantissas[i][1][2] = child_max_mantissas.z;
   }

   for (uint32_t i = child_count; i < 8; i++) {
      dst_node->mantissas[i][0][0] = (uint8_t) 0xff;
      dst_node->mantissas[i][0][1] = (uint8_t) 0xff;
      dst_node->mantissas[i][0][2] = (uint8_t) 0xff;
      dst_node->mantissas[i][1][0] = (uint8_t) 0;
      dst_node->mantissas[i][1][1] = (uint8_t) 0;
      dst_node->mantissas[i][1][2] = (uint8_t) 0;
   }

   dst_node->child_count = (uint8_t) child_count;
   dst_node->type_flags =
      (uint16_t) (args.geometry_type == VK_GEOMETRY_TYPE_INSTANCES_KHR ? (TU_NODE_TYPE_TLAS >> 16) : 0u);
}

__attribute__((__compute_entry)) void
main()
{
   unsigned3 global_invocation_id = load_global_invocation_id();
   /* Revert the order so we start at the root */
   uint32_t global_id = args.header->ir_internal_node_count - 1 - global_invocation_id.x;

   uint32_t intermediate_leaf_node_size = vk_ir_node_size(args.geometry_type);
   uint32_t intermediate_leaf_nodes_size = args.leaf_node_count * intermediate_leaf_node_size;

   nir_global struct vk_ir_box_node *intermediate_internal_nodes =
      (struct vk_ir_box_node *) (args.intermediate_bvh + intermediate_leaf_nodes_size);
   nir_global struct vk_ir_box_node *src_node = &intermediate_internal_nodes[global_id];
   struct vk_ir_box_node src = *src_node;

   nir_global struct tu_instance_descriptor *dst_instances =
      (struct tu_instance_descriptor *) (args.output_bvh - args.output_bvh_offset +
                                         sizeof(struct tu_accel_struct_header));

   bool is_root_node = global_id == args.header->ir_internal_node_count - 1;

   nir_global struct tu_accel_struct_header *header =
      (struct tu_accel_struct_header *) (args.output_bvh - args.output_bvh_offset);

   if (is_root_node) {
      header->instance_flags = (args.geometry_type == VK_GEOMETRY_TYPE_AABBS_KHR ? TU_INSTANCE_ALL_AABB : 0) |
                               /* These will be removed when processing leaf nodes */
                               TU_INSTANCE_ALL_NONOPAQUE | TU_INSTANCE_ALL_OPAQUE;
      args.header->dst_node_offset = 1;
   }

   for (;;) {
      /* Make changes to the current node's BVH offset value visible. */
      barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
              nir_var_mem_global);

      uint32_t bvh_offset = is_root_node ? 0u : src_node->bvh_offset;
      if (bvh_offset == VK_UNKNOWN_BVH_OFFSET)
         continue;

      if (bvh_offset == VK_NULL_BVH_OFFSET)
         break;

      uint32_t found_child_count = 0;
      uint32_t children[8] = { VK_BVH_INVALID_NODE, VK_BVH_INVALID_NODE, VK_BVH_INVALID_NODE, VK_BVH_INVALID_NODE,
                               VK_BVH_INVALID_NODE, VK_BVH_INVALID_NODE, VK_BVH_INVALID_NODE, VK_BVH_INVALID_NODE };

      for (uint32_t i = 0; i < 2; ++i)
         if (src.children[i] != VK_BVH_INVALID_NODE)
            children[found_child_count++] = src.children[i];

      while (found_child_count < 8) {
         int32_t collapsed_child_index = -1;
         float largest_surface_area = -INFINITY;

         for (int32_t i = 0; i < found_child_count; ++i) {
            if (ir_id_to_type(children[i]) != vk_ir_node_internal)
               continue;

            vk_aabb bounds =
               ((nir_global struct vk_ir_node *) (args.intermediate_bvh + ir_id_to_offset(children[i])))->aabb;

            float surface_area = aabb_half_surface_area(bounds);
            if (surface_area > largest_surface_area) {
               largest_surface_area = surface_area;
               collapsed_child_index = i;
            }
         }

         if (collapsed_child_index != -1) {
            nir_global struct vk_ir_box_node *child_node =
               (struct vk_ir_box_node *) (args.intermediate_bvh + ir_id_to_offset(children[collapsed_child_index]));
            uint32_t grandchildren[2] = child_node->children;
            uint32_t valid_grandchild_count = 0;

            if (grandchildren[1] != VK_BVH_INVALID_NODE)
               ++valid_grandchild_count;

            if (grandchildren[0] != VK_BVH_INVALID_NODE)
               ++valid_grandchild_count;
            else
               grandchildren[0] = grandchildren[1];

            if (valid_grandchild_count > 1)
               children[found_child_count++] = grandchildren[1];

            if (valid_grandchild_count > 0)
               children[collapsed_child_index] = grandchildren[0];
            else {
               found_child_count--;
               children[collapsed_child_index] = children[found_child_count];
            }

            child_node->bvh_offset = VK_NULL_BVH_OFFSET;
         } else
            break;
      }

      /* If there is only one child, collapse the current node by setting the
       * child's offset to this node's offset. Otherwise, use an atomic to
       * allocate contiguous space for all of the children.
       */
      uint32_t children_offset = bvh_offset;
      if (found_child_count > 1) {
         children_offset =
            deref_atomic(&args.header->dst_node_offset, found_child_count, ACCESS_COHERENT, nir_atomic_op_iadd);
      }

      vec3 min_offset = INFINITY;
      vec3 max_offset = -INFINITY;
      for (uint32_t i = 0; i < found_child_count; ++i) {
         uint32_t type = ir_id_to_type(children[i]);
         uint32_t offset = ir_id_to_offset(children[i]);
         uint32_t dst_offset;

         dst_offset = children_offset + i;

         if (type == vk_ir_node_internal) {
            nir_global struct vk_ir_box_node *child_node = (struct vk_ir_box_node *)(args.intermediate_bvh + offset);
            child_node->bvh_offset = dst_offset;
         } else {
            encode_leaf_node(type, args.intermediate_bvh + offset,
                             args.output_bvh + sizeof(tu_internal_node) * dst_offset, dst_instances, header);
         }

         vk_aabb child_aabb = ((nir_global struct vk_ir_node *)(args.intermediate_bvh + offset))->aabb;

         min_offset = op_fmin(min_offset, child_aabb.min);
         max_offset = op_fmax(max_offset, child_aabb.max);

         if (found_child_count > 1) {
            set_parent(dst_offset, bvh_offset);
         }
      }

      /* Make changes to the children's BVH offset value available to the other invocations. */
      barrier(SCOPE_NONE, SCOPE_DEVICE, NIR_MEMORY_ACQ_REL | NIR_MEMORY_MAKE_VISIBLE | NIR_MEMORY_MAKE_AVAILABLE,
              nir_var_mem_global);

      if (found_child_count > 1 || found_child_count == 0)
         encode_internal_node(children, children_offset, found_child_count, min_offset, max_offset, bvh_offset);

      break;
   }

   if (is_root_node) {
      header->aabb = src.base.aabb;
      header->bvh_ptr = (uint64_t)args.output_bvh;

      set_parent(0, VK_BVH_INVALID_NODE);
   }
}
