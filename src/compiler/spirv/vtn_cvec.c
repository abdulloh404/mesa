/*
 * Copyright 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "glsl_types.h"
#include "nir.h"
#include "vtn_private.h"

/* nir_cvec_type values are defined to match SpvComponentType. */
#define ASSERT_TYPES_MATCH(nir_name, spv_name) \
   static_assert((unsigned)NIR_CVEC_TYPE_##nir_name == \
                 (unsigned)SpvComponentType##spv_name, "must match")
ASSERT_TYPES_MATCH(FLOAT16, Float16NV);
ASSERT_TYPES_MATCH(FLOAT32, Float32NV);
ASSERT_TYPES_MATCH(FLOAT64, Float64NV);
ASSERT_TYPES_MATCH(SINT8, SignedInt8NV);
ASSERT_TYPES_MATCH(SINT16, SignedInt16NV);
ASSERT_TYPES_MATCH(SINT32, SignedInt32NV);
ASSERT_TYPES_MATCH(SINT64, SignedInt64NV);
ASSERT_TYPES_MATCH(UINT8, UnsignedInt8NV);
ASSERT_TYPES_MATCH(UINT16, UnsignedInt16NV);
ASSERT_TYPES_MATCH(UINT32, UnsignedInt32NV);
ASSERT_TYPES_MATCH(UINT64, UnsignedInt64NV);
ASSERT_TYPES_MATCH(SINT8_PACKED, SignedInt8PackedNV);
ASSERT_TYPES_MATCH(UINT8_PACKED, UnsignedInt8PackedNV);
ASSERT_TYPES_MATCH(FLOAT_E4M3, FloatE4M3NV);
ASSERT_TYPES_MATCH(FLOAT_E5M2, FloatE5M2NV);
#undef ASSERT_TYPES_MATCH

void
vtn_handle_cooperative_vector_type(struct vtn_builder *b, struct vtn_value *val,
                                   SpvOp opcode, const uint32_t *w, unsigned count)
{
   vtn_assert(opcode == SpvOpTypeCooperativeVectorNV);

   b->shader->info.has_cooperative_vector = true;

   struct vtn_type *component_type = vtn_get_type(b, w[2]);

   const uint64_t components = vtn_constant_uint(b, w[3]);

   vtn_fail_if(components == 0 || components > UINT16_MAX,
               "OpTypeCooperativeVectorNV Component Count must be between 1 "
               "and 65535");
   vtn_fail_if(!glsl_type_is_numeric(component_type->type) ||
               !glsl_type_is_scalar(component_type->type),
               "OpTypeCooperativeVectorNV "
               "Component Type must be a scalar numerical type.");

   val->type->base_type = vtn_base_type_cooperative_vector;
   val->type->cvec_desc.element_type = glsl_get_base_type(component_type->type);
   val->type->cvec_desc.components = components;

   /* Used by composite constant handling. */
   val->type->length = components;

   val->type->type = glsl_cvec_type(&val->type->cvec_desc);
   val->type->component_type = component_type;
}

nir_deref_instr *
vtn_create_cvec_temporary(struct vtn_builder *b, const struct glsl_type *t,
                          const char *name)
{
   nir_variable *var = nir_local_variable_create(b->nb.impl, t, name);
   return nir_build_deref_var(&b->nb, var);
}

static nir_deref_instr *
vtn_get_cvec_deref(struct vtn_builder *b, uint32_t value_id)
{
   nir_deref_instr *deref = vtn_get_deref_for_id(b, value_id);
   vtn_assert(glsl_type_is_cvec(deref->type));
   return deref;
}

static struct vtn_pointer *
vtn_cast_pointer_to_byte_pointer(struct vtn_builder *b, struct vtn_pointer *p)
{
   if (!p->type->pointed) {
      /* Untyped pointers are effectively used as byte pointers. */
      struct vtn_type *t = vtn_zalloc(b, struct vtn_type);
      t->base_type = vtn_base_type_scalar;
      t->type = glsl_uint8_t_type();
      t->length = 1;
      return vtn_cast_pointer(b, p, t);
   }

   return p;
}

static nir_cvec_type
vtn_component_type_to_nir(struct vtn_builder *b, uint32_t value)
{
   switch ((SpvComponentType)value) {
   case SpvComponentTypeFloat16NV:
   case SpvComponentTypeFloat32NV:
   case SpvComponentTypeFloat64NV:
   case SpvComponentTypeSignedInt8NV:
   case SpvComponentTypeSignedInt16NV:
   case SpvComponentTypeSignedInt32NV:
   case SpvComponentTypeSignedInt64NV:
   case SpvComponentTypeUnsignedInt8NV:
   case SpvComponentTypeUnsignedInt16NV:
   case SpvComponentTypeUnsignedInt32NV:
   case SpvComponentTypeUnsignedInt64NV:
   case SpvComponentTypeSignedInt8PackedNV:
   case SpvComponentTypeUnsignedInt8PackedNV:
   case SpvComponentTypeFloatE4M3NV:
   case SpvComponentTypeFloatE5M2NV:
      return (nir_cvec_type)value;
   default:
      vtn_fail("Invalid Component Type value %u", value);
   }
}

static nir_cvec_matrix_layout
vtn_cvec_matrix_layout_to_nir(struct vtn_builder *b,
                               SpvCooperativeVectorMatrixLayout layout)
{
   switch (layout) {
   case SpvCooperativeVectorMatrixLayoutRowMajorNV:
      return NIR_CVEC_MATRIX_LAYOUT_ROW_MAJOR;
   case SpvCooperativeVectorMatrixLayoutColumnMajorNV:
      return NIR_CVEC_MATRIX_LAYOUT_COLUMN_MAJOR;
   case SpvCooperativeVectorMatrixLayoutInferencingOptimalNV:
      return NIR_CVEC_MATRIX_LAYOUT_INFERENCING_OPTIMAL;
   case SpvCooperativeVectorMatrixLayoutTrainingOptimalNV:
      return NIR_CVEC_MATRIX_LAYOUT_TRAINING_OPTIMAL;
   default:
      vtn_fail("Unsupported cooperative vector matrix layout %u", layout);
   }
}

static void
vtn_handle_cvec_matmul(struct vtn_builder *b, SpvOp opcode,
                       const uint32_t *w, unsigned count)
{
   const bool has_bias = opcode == SpvOpCooperativeVectorMatrixMulAddNV;

   struct vtn_type *dst_type = vtn_get_type(b, w[1]);
   vtn_assert(dst_type->base_type == vtn_base_type_cooperative_vector);

   nir_deref_instr *input = vtn_get_cvec_deref(b, w[3]);
   const nir_cvec_type input_interp =
      vtn_component_type_to_nir(b, vtn_constant_uint(b, w[4]));

   struct vtn_pointer *matrix =
      vtn_cast_pointer_to_byte_pointer(b, vtn_pointer(b, w[5]));
   nir_def *matrix_offset = vtn_get_nir_ssa(b, w[6]);
   const nir_cvec_type matrix_interp =
      vtn_component_type_to_nir(b, vtn_constant_uint(b, w[7]));

   struct vtn_pointer *bias = NULL;
   nir_def *bias_offset = NULL;
   nir_cvec_type bias_interp = 0;
   if (has_bias) {
      bias = vtn_cast_pointer_to_byte_pointer(b, vtn_pointer(b, w[8]));
      bias_offset = vtn_get_nir_ssa(b, w[9]);
      bias_interp = vtn_component_type_to_nir(b, vtn_constant_uint(b, w[10]));
   }

   unsigned idx = has_bias ? 11 : 8;

   const uint32_t m = vtn_constant_uint(b, w[idx++]);
   const uint32_t k = vtn_constant_uint(b, w[idx++]);
   const nir_cvec_matrix_layout layout =
      vtn_cvec_matrix_layout_to_nir(b, vtn_constant_uint(b, w[idx++]));
   const bool optimal_layout =
      layout == NIR_CVEC_MATRIX_LAYOUT_INFERENCING_OPTIMAL ||
      layout == NIR_CVEC_MATRIX_LAYOUT_TRAINING_OPTIMAL;

   struct vtn_value *transpose_val =
      vtn_value(b, w[idx++], vtn_value_type_constant);
   vtn_fail_if(transpose_val->type->base_type != vtn_base_type_scalar ||
               !glsl_type_is_boolean(transpose_val->type->type),
               "%s Transpose must be a scalar boolean constant",
               spirv_op_to_string(opcode));
   const bool transpose = transpose_val->constant->values[0].b;

   const struct glsl_cvec_description *dst_desc =
      glsl_get_cvec_description(dst_type->type);
   vtn_fail_if(m != dst_desc->components,
               "%s M (%u) must match the number of components of the result "
               "type (%u)", spirv_op_to_string(opcode), m, dst_desc->components);

   /* The optional operands must appear in order, so a MatrixStride is
    * always present if Cooperative Matrix Operands are.
    */
   nir_def *stride = nir_imm_zero(&b->nb, 1, 32);
   if (idx < count) {
      if (!optimal_layout)
         stride = vtn_get_nir_ssa(b, w[idx]);
      idx++;
   }

   const uint32_t operands = idx < count ? w[idx] : 0;
   const bool saturate =
      operands & SpvCooperativeMatrixOperandsSaturatingAccumulationKHRMask;
   const unsigned signed_mask =
      operands & (SpvCooperativeMatrixOperandsMatrixASignedComponentsKHRMask |
                  SpvCooperativeMatrixOperandsMatrixBSignedComponentsKHRMask |
                  SpvCooperativeMatrixOperandsMatrixCSignedComponentsKHRMask |
                  SpvCooperativeMatrixOperandsMatrixResultSignedComponentsKHRMask);

   nir_deref_instr *dst =
      vtn_create_cvec_temporary(b, dst_type->type, "cvec_matmul");

   /* OpCooperativeVectorMatrixMul[Add]NV has no Memory Operands, but the
    * matrix or bias pointer may still be decorated NonUniform.
    */
   const enum gl_access_qualifier access =
      ACCESS_NON_WRITEABLE | ACCESS_RESTRICT |
      ((matrix->access | (has_bias ? bias->access : 0)) & ACCESS_NON_UNIFORM);

   if (has_bias) {
      nir_cvec_matmuladd(&b->nb, &dst->def, &input->def,
                         vtn_pointer_to_ssa(b, matrix), matrix_offset,
                         vtn_pointer_to_ssa(b, bias), bias_offset, stride,
                         .input_interpretation = input_interp,
                         .matrix_interpretation = matrix_interp,
                         .bias_interpretation = bias_interp,
                         .cvec_matrix_layout = layout,
                         .matmul_k = k,
                         .matrix_transpose = transpose,
                         .cmat_signed_mask = signed_mask,
                         .saturate = saturate,
                         .access = access);
   } else {
      nir_cvec_matmul(&b->nb, &dst->def, &input->def,
                      vtn_pointer_to_ssa(b, matrix), matrix_offset, stride,
                      .input_interpretation = input_interp,
                      .matrix_interpretation = matrix_interp,
                      .cvec_matrix_layout = layout,
                      .matmul_k = k,
                      .matrix_transpose = transpose,
                      .cmat_signed_mask = signed_mask,
                      .saturate = saturate,
                      .access = access);
   }

   vtn_push_var_ssa(b, w[2], dst->var);
}

void
vtn_handle_cooperative_vector_instruction(struct vtn_builder *b, SpvOp opcode,
                                          const uint32_t *w, unsigned count)
{
   switch (opcode) {
   case SpvOpCooperativeVectorLoadNV: {
      struct vtn_pointer *src =
         vtn_cast_pointer_to_byte_pointer(b, vtn_pointer(b, w[3]));
      struct vtn_type *dst_type = vtn_get_type(b, w[1]);

      nir_def *offset = vtn_get_nir_ssa(b, w[4]);

      SpvMemoryAccessMask access = SpvMemoryAccessMaskNone;
      if (count > 5) {
         unsigned idx = 5, alignment;
         SpvScope scope = SpvScopeInvocation;
         vtn_get_mem_operands(b, w, count, &idx, &access, &alignment, NULL, &scope);
         vtn_emit_make_visible_barrier(b, access, scope, src->mode);
      }

      nir_deref_instr *dst =
         vtn_create_cvec_temporary(b, dst_type->type, "cvec_load");
      nir_cvec_load(&b->nb, &dst->def, vtn_pointer_to_ssa(b, src), offset,
                    .access = src->access | vtn_access_from_spirv(access));
      vtn_push_var_ssa(b, w[2], dst->var);
      break;
   }

   case SpvOpCooperativeVectorStoreNV: {
      struct vtn_pointer *dest =
         vtn_cast_pointer_to_byte_pointer(b, vtn_pointer(b, w[1]));

      nir_def *offset = vtn_get_nir_ssa(b, w[2]);
      nir_deref_instr *src = vtn_get_cvec_deref(b, w[3]);

      SpvMemoryAccessMask access = SpvMemoryAccessMaskNone;
      SpvScope scope = SpvScopeInvocation;
      if (count > 4) {
         unsigned idx = 4, alignment;
         vtn_get_mem_operands(b, w, count, &idx, &access, &alignment, &scope, NULL);
      }

      nir_cvec_store(&b->nb, vtn_pointer_to_ssa(b, dest), &src->def, offset,
                     .access = dest->access | vtn_access_from_spirv(access));

      vtn_emit_make_available_barrier(b, access, scope, dest->mode);

      break;
   }

   case SpvOpCooperativeVectorMatrixMulNV:
   case SpvOpCooperativeVectorMatrixMulAddNV:
      vtn_handle_cvec_matmul(b, opcode, w, count);
      break;

   case SpvOpBitcast: {
      struct vtn_type *dst_type = vtn_get_type(b, w[1]);
      vtn_assert(dst_type->base_type == vtn_base_type_cooperative_vector);
      nir_deref_instr *src = vtn_get_cvec_deref(b, w[3]);

      const struct glsl_cvec_description *dst_desc =
         glsl_get_cvec_description(dst_type->type);
      const struct glsl_cvec_description *src_desc =
         glsl_get_cvec_description(src->type);
      vtn_fail_if(dst_desc->components != src_desc->components ||
                  glsl_get_bit_size(glsl_get_cvec_element(dst_type->type)) !=
                  glsl_get_bit_size(glsl_get_cvec_element(src->type)),
                  "OpBitcast on cooperative vectors requires matching "
                  "component count and bit size");

      nir_deref_instr *dst =
         vtn_create_cvec_temporary(b, dst_type->type, "cvec_bitcast");
      nir_cvec_bitcast(&b->nb, &dst->def, &src->def);
      vtn_push_var_ssa(b, w[2], dst->var);
      break;
   }

   default:
      UNREACHABLE("Unexpected opcode for cooperative vector instruction");
   }
}

static void
cvec_conversion_decoration_cb(struct vtn_builder *b, UNUSED struct vtn_value *val,
                              UNUSED int member,
                              const struct vtn_decoration *dec, void *data)
{
   if (dec->decoration == SpvDecorationFPRoundingMode)
      *(nir_rounding_mode *)data = vtn_rounding_mode_to_nir(b, dec->operands[0]);
}

void
vtn_handle_cooperative_vector_alu(struct vtn_builder *b, struct vtn_value *dest_val,
                                  const struct glsl_type *dest_type, SpvOp opcode,
                                  const uint32_t *w, unsigned count)
{
   vtn_assert(glsl_type_is_cvec(dest_type));

   switch (opcode) {
   case SpvOpConvertFToU:
   case SpvOpConvertFToS:
   case SpvOpConvertSToF:
   case SpvOpConvertUToF:
   case SpvOpUConvert:
   case SpvOpSConvert:
   case SpvOpFConvert: {
      nir_deref_instr *src = vtn_get_cvec_deref(b, w[3]);

      /* The Convert operations define whether integers are interpreted
       * as signed or unsigned regardless of their original type.  So take
       * note of that in the intrinsic.  Reuse nir_cmat_signed for that.
       */
      const unsigned signed_mask =
         (vtn_convert_op_src_type(opcode) == nir_type_int ? NIR_CMAT_A_SIGNED : 0) |
         (vtn_convert_op_dst_type(opcode) == nir_type_int ? NIR_CMAT_RESULT_SIGNED : 0);

      nir_rounding_mode rounding_mode = nir_rounding_mode_undef;
      vtn_foreach_decoration(b, dest_val, cvec_conversion_decoration_cb, &rounding_mode);
      nir_deref_instr *dst =
         vtn_create_cvec_temporary(b, dest_type, "cvec_convert");
      nir_cvec_convert(&b->nb, &dst->def, &src->def,
                       .cmat_signed_mask = signed_mask,
                       .rounding_mode = rounding_mode,
                       .fp_math_ctrl = b->nb.fp_math_ctrl);
      vtn_push_var_ssa(b, w[2], dst->var);
      break;
   }

   case SpvOpFNegate:
   case SpvOpSNegate:
   case SpvOpNot: {
      nir_deref_instr *src = vtn_get_cvec_deref(b, w[3]);

      bool swap = false;
      unsigned extra_fp_math_ctrl = nir_fp_fast_math;
      nir_op op = vtn_nir_alu_op_for_spirv_opcode(b, opcode, &swap, &extra_fp_math_ctrl);
      b->nb.fp_math_ctrl |= extra_fp_math_ctrl;
      vtn_assert(!swap);

      nir_deref_instr *dst =
         vtn_create_cvec_temporary(b, dest_type, "cvec_unary");
      nir_cvec_unary_op(&b->nb, &dst->def, &src->def,
                        .alu_op = op,
                        .fp_math_ctrl = b->nb.fp_math_ctrl);
      vtn_push_var_ssa(b, w[2], dst->var);
      break;
   }

   case SpvOpFAdd:
   case SpvOpFSub:
   case SpvOpFMul:
   case SpvOpFDiv:
   case SpvOpIAdd:
   case SpvOpISub:
   case SpvOpIMul:
   case SpvOpSDiv:
   case SpvOpUDiv:
   case SpvOpShiftRightLogical:
   case SpvOpShiftRightArithmetic:
   case SpvOpShiftLeftLogical:
   case SpvOpBitwiseOr:
   case SpvOpBitwiseXor:
   case SpvOpBitwiseAnd: {
      bool swap = false;
      unsigned extra_fp_math_ctrl = nir_fp_fast_math;

      nir_deref_instr *vec_a = vtn_get_cvec_deref(b, w[3]);

      nir_op op = vtn_nir_alu_op_for_spirv_opcode(b, opcode, &swap, &extra_fp_math_ctrl);
      b->nb.fp_math_ctrl |= extra_fp_math_ctrl;
      vtn_assert(!swap);

      nir_deref_instr *dst =
         vtn_create_cvec_temporary(b, dest_type, "cvec_binary");

      /* The shift amount of the shift operations may be a scalar. */
      struct vtn_ssa_value *src_b = vtn_ssa_value(b, w[4]);
      if (glsl_type_is_cvec(src_b->type)) {
         nir_deref_instr *vec_b = vtn_get_cvec_deref(b, w[4]);
         nir_cvec_binary_op(&b->nb, &dst->def, &vec_a->def, &vec_b->def,
                            .alu_op = op,
                            .fp_math_ctrl = b->nb.fp_math_ctrl);
      } else {
         vtn_assert(glsl_type_is_scalar(src_b->type));
         nir_cvec_scalar_op(&b->nb, &dst->def, &vec_a->def, src_b->def,
                            .alu_op = op,
                            .fp_math_ctrl = b->nb.fp_math_ctrl);
      }
      vtn_push_var_ssa(b, w[2], dst->var);
      break;
   }

   case SpvOpVectorTimesScalar: {
      nir_deref_instr *vec = vtn_get_cvec_deref(b, w[3]);

      struct vtn_ssa_value *scalar_val = vtn_ssa_value(b, w[4]);
      vtn_assert(glsl_type_is_scalar(scalar_val->type));
      nir_op op = glsl_type_is_integer(scalar_val->type) ? nir_op_imul : nir_op_fmul;

      nir_deref_instr *dst =
         vtn_create_cvec_temporary(b, dest_type, "cvec_times_scalar");
      nir_cvec_scalar_op(&b->nb, &dst->def, &vec->def, scalar_val->def,
                         .alu_op = op,
                         .fp_math_ctrl = b->nb.fp_math_ctrl);
      vtn_push_var_ssa(b, w[2], dst->var);
      break;
   }

   default:
      vtn_fail_with_opcode("invalid cooperative vector alu instruction", opcode);
   }
}

struct vtn_ssa_value *
vtn_cooperative_vector_extract(struct vtn_builder *b, struct vtn_ssa_value *vec,
                               const uint32_t *indices, unsigned num_indices)
{
   vtn_assert(glsl_type_is_cvec(vec->type));
   nir_deref_instr *vec_deref = vtn_get_deref_for_ssa_value(b, vec);

   vtn_assert(num_indices == 1);
   nir_def *index = nir_imm_intN_t(&b->nb, indices[0], 32);

   const struct glsl_type *element_type = glsl_get_cvec_element(vec->type);
   struct vtn_ssa_value *ret = vtn_create_ssa_value(b, element_type);
   ret->def = nir_cvec_extract(&b->nb, glsl_get_bit_size(element_type),
                               &vec_deref->def, index);
   return ret;
}

struct vtn_ssa_value *
vtn_cooperative_vector_insert(struct vtn_builder *b, struct vtn_ssa_value *vec,
                              struct vtn_ssa_value *insert, const uint32_t *indices,
                              unsigned num_indices)
{
   vtn_assert(glsl_type_is_cvec(vec->type));
   nir_deref_instr *vec_deref = vtn_get_deref_for_ssa_value(b, vec);

   vtn_assert(num_indices == 1);
   nir_def *index = nir_imm_intN_t(&b->nb, indices[0], 32);

   nir_deref_instr *dst = vtn_create_cvec_temporary(b, vec_deref->type, "cvec_insert");
   nir_cvec_insert(&b->nb, &dst->def, insert->def, &vec_deref->def, index);

   struct vtn_ssa_value *ret = vtn_create_ssa_value(b, dst->type);
   vtn_set_ssa_value_var(b, ret, dst->var);
   return ret;
}
