/*
 * Copyright 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

/**
 * \file intel_nir_lower_cvec.c
 * Lower cooperative-vector operations.
 *
 * Lower opaque values and element operations to per-invocation scalar arrays,
 * then lower byte-addressed load/store operations.
 */

#include "intel_nir.h"
#include "compiler/nir/nir_builder.h"
#include "compiler/nir/nir_deref.h"

static bool
lower_cvec_filter(const nir_instr *instr, const void *data)
{
   if (instr->type != nir_instr_type_intrinsic)
      return false;

   const nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
   return intrin->intrinsic == nir_intrinsic_cvec_load ||
          intrin->intrinsic == nir_intrinsic_cvec_store;
}

static const glsl_type *
cvec_array_element_type(nir_deref_instr *deref)
{
   assert(glsl_type_is_array(deref->type));
   const glsl_type *element = glsl_get_array_element(deref->type);
   assert(glsl_type_is_scalar(element));
   return element;
}

static nir_def *
load_array_element_imm_access(nir_builder *b, nir_deref_instr *array,
                              unsigned index,
                              enum gl_access_qualifier access)
{
   return nir_load_deref_with_access(
      b, nir_build_deref_array_imm(b, array, index), access);
}

static nir_def *
load_array_element_imm(nir_builder *b, nir_deref_instr *array,
                       unsigned index)
{
   return load_array_element_imm_access(b, array, index, 0);
}

static void
store_array_element_imm_access(nir_builder *b, nir_deref_instr *array,
                               unsigned index, nir_def *value,
                               enum gl_access_qualifier access)
{
   nir_store_deref_with_access(
      b, nir_build_deref_array_imm(b, array, index), value, 0x1, access);
}

static void
store_array_element_imm(nir_builder *b, nir_deref_instr *array,
                        unsigned index, nir_def *value)
{
   store_array_element_imm_access(b, array, index, value, 0);
}

/* Cast a logical or physical pointer source to an element-typed deref usable
 * with nir_build_deref_ptr_as_array.
 */
static nir_deref_instr *
cast_pointer_deref(nir_builder *b, nir_src src, const glsl_type *element_type)
{
   const unsigned bytes = glsl_get_bit_size(element_type) / 8;
   nir_deref_instr *deref = nir_src_as_deref(src);
   if (deref != NULL) {
      return nir_build_deref_cast(b, &deref->def, deref->modes,
                                  element_type, bytes);
   }

   return nir_build_deref_cast(b, src.ssa, nir_var_mem_global,
                               element_type, bytes);
}

static nir_deref_instr *
pointer_element_deref(nir_builder *b, nir_deref_instr *pointer,
                      nir_def *byte_offset)
{
   const unsigned bytes = glsl_get_bit_size(pointer->type) / 8;
   nir_def *index = nir_udiv_imm(b, byte_offset, bytes);
   return nir_build_deref_ptr_as_array(
      b, pointer, nir_u2uN(b, index, pointer->def.bit_size));
}

static void
lower_cvec_load_store(nir_builder *b, nir_intrinsic_instr *intrin)
{
   const bool load = intrin->intrinsic == nir_intrinsic_cvec_load;
   const unsigned vec_src = load ? 0 : 1;
   const unsigned ptr_src = load ? 1 : 0;

   nir_deref_instr *array = nir_src_as_deref(intrin->src[vec_src]);
   assert(array != NULL && glsl_type_is_array(array->type));

   const glsl_type *element_type = cvec_array_element_type(array);
   const unsigned components = glsl_array_size(array->type);
   const unsigned bytes = glsl_get_bit_size(element_type) / 8;
   const enum gl_access_qualifier access = nir_intrinsic_access(intrin);
   nir_deref_instr *pointer =
      cast_pointer_deref(b, intrin->src[ptr_src], element_type);
   nir_def *base_offset = intrin->src[2].ssa;

   for (unsigned i = 0; i < components; i++) {
      nir_deref_instr *array_element = nir_build_deref_array_imm(b, array, i);
      nir_def *offset = nir_iadd_imm(b, base_offset, i * bytes);
      nir_deref_instr *memory_element =
         pointer_element_deref(b, pointer, offset);

      if (load) {
         nir_def *value =
            nir_load_deref_with_access(b, memory_element, access);
         nir_store_deref(b, array_element, value, 0x1);
      } else {
         nir_def *value = nir_load_deref(b, array_element);
         nir_store_deref_with_access(b, memory_element, value, 0x1, access);
      }
   }
}

static nir_def *
lower_cvec_instr(nir_builder *b, nir_instr *instr, void *data)
{
   lower_cvec_load_store(b, nir_instr_as_intrinsic(instr));
   return NIR_LOWER_INSTR_PROGRESS_REPLACE;
}

static const glsl_type *
lower_cvec_type(const glsl_type *type, struct hash_table *types)
{
   struct hash_entry *entry = _mesa_hash_table_search(types, type);
   if (entry)
      return entry->data;

   const glsl_type *lowered = type;
   if (glsl_type_is_cvec(type)) {
      lowered = glsl_array_type(glsl_get_cvec_element(type),
                                type->cvec_desc.components, 0);
   } else if (glsl_type_is_array(type)) {
      const glsl_type *element =
         lower_cvec_type(glsl_get_array_element(type), types);
      if (element != glsl_get_array_element(type))
         lowered = glsl_array_type(element, glsl_array_size(type), 0);
   } else if (glsl_type_is_struct(type)) {
      unsigned count = glsl_get_length(type);
      glsl_struct_field *fields = ralloc_array(types, glsl_struct_field, count);
      bool changed = false;

      for (unsigned i = 0; i < count; i++) {
         fields[i] = *glsl_get_struct_field_data(type, i);
         fields[i].type = lower_cvec_type(fields[i].type, types);
         changed |= fields[i].type != glsl_get_struct_field(type, i);
      }

      if (changed) {
         lowered = glsl_struct_type(fields, count, glsl_get_type_name(type),
                                    type->packed);
      }

      ralloc_free(fields);
   }

   _mesa_hash_table_insert(types, type, (void *)lowered);
   return lowered;
}

static nir_deref_instr *
cvec_element_deref(nir_builder *b, nir_deref_instr *array, nir_def *index)
{
   return nir_build_deref_array(b, array,
                                nir_u2uN(b, index, array->def.bit_size));
}

static nir_op
cvec_conversion_op(nir_intrinsic_instr *intrin)
{
   enum glsl_base_type dst = glsl_get_base_type(glsl_get_array_element(
      nir_src_as_deref(intrin->src[0])->type));
   enum glsl_base_type src = glsl_get_base_type(glsl_get_array_element(
      nir_src_as_deref(intrin->src[1])->type));
   nir_cmat_signed sign = nir_intrinsic_cmat_signed_mask(intrin);

   if (glsl_base_type_is_integer(src)) {
      src = sign & NIR_CMAT_A_SIGNED ?
         glsl_signed_base_type_of(src) : glsl_unsigned_base_type_of(src);
   }

   if (glsl_base_type_is_integer(dst)) {
      dst = sign & NIR_CMAT_RESULT_SIGNED ?
         glsl_signed_base_type_of(dst) : glsl_unsigned_base_type_of(dst);
   }

   return src == dst ? nir_op_mov :
      nir_type_conversion_op(nir_get_nir_type_for_glsl_base_type(src),
                             nir_get_nir_type_for_glsl_base_type(dst),
                             nir_intrinsic_rounding_mode(intrin));
}

static bool
lower_cvec_element_op(nir_builder *b, nir_intrinsic_instr *intrin, void *data)
{
   b->cursor = nir_before_instr(&intrin->instr);
   nir_deref_instr *dst;

   switch (intrin->intrinsic) {
   case nir_intrinsic_cvec_length:
      nir_def_replace(&intrin->def,
                      nir_imm_int(b, nir_intrinsic_cvec_desc(intrin).components));
      return true;

   case nir_intrinsic_cvec_extract:
      nir_def_replace(&intrin->def, nir_load_deref(b, cvec_element_deref(
         b, nir_src_as_deref(intrin->src[0]), intrin->src[1].ssa)));
      return true;

   case nir_intrinsic_cvec_insert: {
      dst = nir_src_as_deref(intrin->src[0]);
      nir_deref_instr *src = nir_src_as_deref(intrin->src[2]);

      if (dst != src)
         nir_copy_deref(b, dst, src);

      nir_store_deref(b, cvec_element_deref(b, dst, intrin->src[3].ssa),
                      intrin->src[1].ssa, 1);
      break;
   }

   case nir_intrinsic_cvec_copy:
      nir_copy_deref(b, nir_src_as_deref(intrin->src[0]),
                      nir_src_as_deref(intrin->src[1]));
      break;

   case nir_intrinsic_copy_deref: {
      dst = nir_src_as_deref(intrin->src[0]);
      nir_deref_instr *src = nir_src_as_deref(intrin->src[1]);

      if (glsl_type_is_vector_or_scalar(dst->type))
         return false;

      nir_copy_deref_with_access(b, dst, src,
                                 nir_intrinsic_dst_access(intrin),
                                 nir_intrinsic_src_access(intrin));
      break;
   }

   case nir_intrinsic_cvec_construct:
   case nir_intrinsic_cvec_convert:
   case nir_intrinsic_cvec_unary_op:
   case nir_intrinsic_cvec_binary_op:
   case nir_intrinsic_cvec_scalar_op:
   case nir_intrinsic_cvec_bitcast: {
      dst = nir_src_as_deref(intrin->src[0]);

      if (nir_intrinsic_has_fp_math_ctrl(intrin))
         b->fp_math_ctrl = nir_intrinsic_fp_math_ctrl(intrin);

      unsigned count = glsl_array_size(dst->type);
      for (unsigned i = 0; i < count; i++) {
         nir_def *value;

         if (intrin->intrinsic == nir_intrinsic_cvec_construct) {
            value = intrin->src[1].ssa;
         } else {
            value = load_array_element_imm(b, nir_src_as_deref(intrin->src[1]), i);

            if (intrin->intrinsic == nir_intrinsic_cvec_convert) {
               value = nir_build_alu1(b, cvec_conversion_op(intrin), value);
            } else if (intrin->intrinsic != nir_intrinsic_cvec_bitcast) {
               nir_op op = nir_intrinsic_alu_op(intrin);

               if (intrin->intrinsic == nir_intrinsic_cvec_unary_op) {
                  value = nir_build_alu1(b, op, value);
               } else {
                  nir_def *rhs = intrin->intrinsic == nir_intrinsic_cvec_scalar_op ?
                     intrin->src[2].ssa :
                     load_array_element_imm(b, nir_src_as_deref(intrin->src[2]), i);

                  if (op == nir_op_ishl || op == nir_op_ishr || op == nir_op_ushr)
                     rhs = nir_u2u32(b, rhs);

                  value = nir_build_alu2(b, op, value, rhs);
               }
            }
         }

         store_array_element_imm(b, dst, i, value);
      }

      b->fp_math_ctrl = nir_fp_fast_math;
      break;
   }

   default:
      return false;
   }

   nir_instr_remove(&intrin->instr);
   return true;
}

static bool
lower_cvec_to_arrays(nir_shader *shader)
{
   struct hash_table *types = _mesa_pointer_hash_table_create(NULL);

   nir_foreach_variable_in_shader(var, shader)
      var->type = lower_cvec_type(var->type, types);

   nir_foreach_function_impl(impl, shader) {
      nir_foreach_function_temp_variable(var, impl)
         var->type = lower_cvec_type(var->type, types);

      nir_foreach_block(block, impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type == nir_instr_type_deref) {
               nir_deref_instr *deref = nir_instr_as_deref(instr);
               deref->type = lower_cvec_type(deref->type, types);
            }
         }
      }
   }

   _mesa_hash_table_destroy(types, NULL);

   return nir_shader_intrinsics_pass(shader, lower_cvec_element_op,
                                     nir_metadata_control_flow, NULL);
}

bool
intel_nir_lower_cvec(nir_shader *shader)
{
   bool progress = false;
   if (shader->info.has_cooperative_vector) {
      progress |= lower_cvec_to_arrays(shader);
      progress |= nir_opt_deref(shader);
      progress |= nir_opt_dce(shader);
   }

   progress |= nir_shader_lower_instructions(shader, lower_cvec_filter,
                                             lower_cvec_instr, NULL);
   return progress;
}
