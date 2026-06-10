/*
 * Copyright 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

/**
 * \file intel_nir_lower_cvec.c
 * Lower cooperative-vector operations.
 *
 * Lower opaque values and element operations to per-invocation scalar arrays,
 * then lower byte-addressed load/store and matrix-vector operations.
 */

#include "intel_nir.h"
#include "compiler/nir/nir_builder.h"
#include "compiler/nir/nir_deref.h"

struct cvec_array_info {
   nir_deref_instr *deref;
   const glsl_type *element_type;
   enum glsl_base_type element_base_type;
   unsigned components;
};

static struct cvec_array_info
cvec_array_info(nir_deref_instr *deref)
{
   assert(deref != NULL && glsl_type_is_array(deref->type));
   const glsl_type *element_type = glsl_get_array_element(deref->type);
   assert(glsl_type_is_scalar(element_type));

   return (struct cvec_array_info) {
      .deref = deref,
      .element_type = element_type,
      .element_base_type = glsl_get_base_type(element_type),
      .components = glsl_array_size(deref->type),
   };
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

static nir_def *
read_array_element_imm(nir_builder *b, const struct cvec_array_info *info,
                       unsigned index)
{
   return load_array_element_imm(b, info->deref, index);
}

static const glsl_type *
uint_type_for_bits(unsigned bits)
{
   switch (bits) {
   case 8:  return glsl_uint8_t_type();
   case 16: return glsl_uint16_t_type();
   case 32: return glsl_uint_type();
   case 64: return glsl_uint64_t_type();
   default: UNREACHABLE("invalid cooperative-vector element size");
   }
}

static nir_def *
load_array_element(nir_builder *b, nir_deref_instr *array, nir_def *index)
{
   return nir_load_deref(
      b, nir_build_deref_array(b, array,
                               nir_i2iN(b, index, array->def.bit_size)));
}

static void
store_array_element(nir_builder *b, nir_deref_instr *array, nir_def *index,
                    nir_def *value)
{
   nir_store_deref(
      b, nir_build_deref_array(b, array,
                               nir_i2iN(b, index, array->def.bit_size)),
      value, 0x1);
}

/* Check whether any dynamic part of the deref chain is divergent.  We
 * can't just look at deref->def.divergent because bindless SSBO derefs
 * are per-lane even when every lane picks the same descriptor.
 */
static bool
deref_has_divergent_part(const nir_deref_instr *deref)
{
   const nir_deref_instr *root = deref;

   for (const nir_deref_instr *d = deref; d;
        d = nir_deref_instr_parent(d)) {
      root = d;

      if ((d->deref_type == nir_deref_type_array ||
           d->deref_type == nir_deref_type_ptr_as_array) &&
          d->arr.index.ssa->divergent)
         return true;
   }

   /* A cast root can wrap a divergent pointer directly (e.g. from a phi or
    * bcsel) without any array index along the chain.
    */
   return root->deref_type == nir_deref_type_cast &&
          root->parent.ssa->divergent;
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

static nir_def *
load_element_at(nir_builder *b, nir_deref_instr *pointer,
                nir_def *byte_offset, enum gl_access_qualifier access)
{
   const unsigned bytes = glsl_get_bit_size(pointer->type) / 8;
   nir_def *index = nir_udiv_imm(b, byte_offset, bytes);
   nir_deref_instr *element = nir_build_deref_ptr_as_array(
      b, pointer, nir_u2uN(b, index, pointer->def.bit_size));

   return nir_load_deref_with_access(b, element, access);
}

static void
store_element_at(nir_builder *b, nir_deref_instr *pointer,
                 nir_def *byte_offset, nir_def *value,
                 enum gl_access_qualifier access)
{
   const unsigned bytes = glsl_get_bit_size(pointer->type) / 8;
   nir_def *index = nir_udiv_imm(b, byte_offset, bytes);
   nir_deref_instr *element = nir_build_deref_ptr_as_array(
      b, pointer, nir_u2uN(b, index, pointer->def.bit_size));

   nir_store_deref_with_access(b, element, value, 0x1, access);
}

static void
lower_cvec_load_store(nir_builder *b, nir_intrinsic_instr *intrin)
{
   const bool load = intrin->intrinsic == nir_intrinsic_cvec_load;
   const unsigned vec_src = load ? 0 : 1;
   const unsigned ptr_src = load ? 1 : 0;

   struct cvec_array_info array =
      cvec_array_info(nir_src_as_deref(intrin->src[vec_src]));
   const unsigned bytes = glsl_get_bit_size(array.element_type) / 8;
   const enum gl_access_qualifier access = nir_intrinsic_access(intrin);
   nir_deref_instr *pointer =
      cast_pointer_deref(b, intrin->src[ptr_src], array.element_type);
   nir_def *base_offset = intrin->src[2].ssa;

   for (unsigned i = 0; i < array.components; i++) {
      nir_def *offset = nir_iadd_imm(b, base_offset, i * bytes);
      if (load) {
         store_array_element_imm(
            b, array.deref, i,
            load_element_at(b, pointer, offset, access));
      } else {
         store_element_at(b, pointer, offset,
                          read_array_element_imm(b, &array, i), access);
      }
   }
}

static nir_def *
f32_to_sint8_rtne_sat(nir_builder *b, nir_def *value)
{
   assert(value->bit_size == 32);

   nir_def *rounded = nir_fround_even(b, value);
   nir_def *clamped =
      nir_fmin(b, nir_fmax(b, rounded, nir_imm_float(b, -128.0)),
               nir_imm_float(b, 127.0));

   return nir_f2i32(b, clamped);
}

static nir_def *
integer_to_sint8_sat(nir_builder *b, nir_def *value, bool src_signed)
{
   nir_def *extended = src_signed ? nir_i2i32(b, value)
                                  : nir_u2u32(b, value);

   return src_signed ?
      nir_imin_imm(b, nir_imax_imm(b, extended, -128), 127) :
      nir_umin_imm(b, extended, 127);
}

static enum glsl_matrix_layout
cvec_matrix_layout(nir_cvec_matrix_layout layout)
{
   switch (layout) {
   case NIR_CVEC_MATRIX_LAYOUT_ROW_MAJOR:
   case NIR_CVEC_MATRIX_LAYOUT_INFERENCING_OPTIMAL:
   case NIR_CVEC_MATRIX_LAYOUT_TRAINING_OPTIMAL:
      return GLSL_MATRIX_LAYOUT_ROW_MAJOR;

   case NIR_CVEC_MATRIX_LAYOUT_COLUMN_MAJOR:
      return GLSL_MATRIX_LAYOUT_COLUMN_MAJOR;

   default:
      UNREACHABLE("invalid cooperative vector matrix layout");
   }
}

struct matmul_info {
   struct cvec_array_info dst;
   struct cvec_array_info input;

   nir_deref_instr *matrix_cast32;
   nir_def *matrix_offset;
   nir_def *stride;

   nir_deref_instr *bias_cast;
   nir_def *bias_offset;

   nir_def *matrix_raw_ptr;
   nir_def *bias_raw_ptr;

   /* Original derefs, kept so the waterfall loop can broadcast their
    * dynamic parts.
    */
   nir_deref_instr *matrix_deref;
   nir_deref_instr *bias_deref;
   bool has_bias;

   enum gl_access_qualifier access;
   nir_cvec_type input_interp;
   nir_cvec_type matrix_interp;
   nir_cvec_type bias_interp;
   enum glsl_matrix_layout layout;
   unsigned M;
   unsigned K;
   bool saturate;
   bool input_signed;
   bool result_signed;
};

static unsigned
cvec_type_size_B(nir_cvec_type type)
{
   switch (type) {
   case NIR_CVEC_TYPE_SINT8:
   case NIR_CVEC_TYPE_FLOAT_E4M3:
   case NIR_CVEC_TYPE_FLOAT_E5M2:
      return 1;

   case NIR_CVEC_TYPE_FLOAT16:
      return 2;

   case NIR_CVEC_TYPE_FLOAT32:
   case NIR_CVEC_TYPE_SINT32:
      return 4;

   default:
      UNREACHABLE("unsupported cooperative-vector type");
   }
}

static bool
matmul_is_int8(const struct matmul_info *mm)
{
   return mm->matrix_interp == NIR_CVEC_TYPE_SINT8;
}

static unsigned
matmul_packing_factor(const struct matmul_info *mm)
{
   return matmul_is_int8(mm) ? 4 : 2;
}

static unsigned
matmul_k_tile_width(const struct matmul_info *mm)
{
   return 8 * matmul_packing_factor(mm);
}

static nir_def *
input_elem_dpas_imm(nir_builder *b, const struct matmul_info *mm, unsigned k)
{
   switch (mm->input_interp) {
   case NIR_CVEC_TYPE_FLOAT16:
   case NIR_CVEC_TYPE_FLOAT_E4M3:
   case NIR_CVEC_TYPE_FLOAT_E5M2:
      /* Vulkan allows keeping full FP16 precision for FP16 inputs interpreted
       * as lower-precision floats (e.g. FP8).
       */
      assert(mm->input.element_base_type == GLSL_TYPE_FLOAT16);
      return read_array_element_imm(b, &mm->input, k);

   case NIR_CVEC_TYPE_SINT8_PACKED: {
      nir_def *dword = read_array_element_imm(b, &mm->input, k / 4);
      return nir_channel(b, nir_unpack_bits(b, dword, 8), k % 4);
   }

   case NIR_CVEC_TYPE_SINT8:
      if (mm->input.element_base_type == GLSL_TYPE_FLOAT) {
         return nir_i2i8(b, f32_to_sint8_rtne_sat(
                              b, read_array_element_imm(b, &mm->input, k)));
      }
      return nir_i2i8(b, integer_to_sint8_sat(
                           b, read_array_element_imm(b, &mm->input, k),
                           mm->input_signed));

   default:
      UNREACHABLE("invalid input interpretation");
   }
}

static nir_def *
build_b_operand(nir_builder *b, const struct matmul_info *mm, unsigned kt)
{
   nir_def *comps[8];
   const unsigned packing_factor = matmul_packing_factor(mm);
   const unsigned k_tile_width = matmul_k_tile_width(mm);
   const unsigned bits = 32 / packing_factor;

   const bool direct_packed_int8 =
      matmul_is_int8(mm) &&
      mm->input_interp == NIR_CVEC_TYPE_SINT8_PACKED &&
      mm->input.element_base_type == GLSL_TYPE_UINT &&
      mm->input.components == DIV_ROUND_UP(mm->K, 4);

   if (direct_packed_int8) {
      for (unsigned c = 0; c < ARRAY_SIZE(comps); c++) {
         const unsigned d = kt * ARRAY_SIZE(comps) + c;

         /* Bytes beyond K in the final packed dword need not be zero: the
          * A-tile loader zeros the corresponding matrix elements.
          */
         comps[c] = d * packing_factor < mm->K ?
            load_array_element_imm(b, mm->input.deref, d) :
            nir_imm_int(b, 0);
      }

      return nir_vec(b, comps, ARRAY_SIZE(comps));
   }

   for (unsigned c = 0; c < ARRAY_SIZE(comps); c++) {
      nir_def *elems[4];

      for (unsigned j = 0; j < packing_factor; j++) {
         const unsigned k = kt * k_tile_width + c * packing_factor + j;
         elems[j] = k < mm->K ?
            input_elem_dpas_imm(b, mm, k) : nir_imm_intN_t(b, 0, bits);
      }

      comps[c] = nir_pack_bits(b, nir_vec(b, elems, packing_factor), 32);
   }

   return nir_vec(b, comps, ARRAY_SIZE(comps));
}

static nir_def *
build_a_operand(nir_builder *b, const struct matmul_info *mm,
                unsigned mt, unsigned kt)
{
   nir_intrinsic_instr *load;
   if (mm->matrix_raw_ptr != NULL) {
      load = nir_intrinsic_instr_create(
         b->shader, nir_intrinsic_load_cvec_tile_global_intel);
      nir_def *base = nir_iadd(b, mm->matrix_raw_ptr,
                               nir_u2u64(b, mm->matrix_offset));
      load->src[0] = nir_src_for_ssa(base);
      load->src[1] = nir_src_for_ssa(nir_u2u64(b, mm->stride));
   } else {
      load = nir_intrinsic_instr_create(
         b->shader, nir_intrinsic_load_cvec_tile_deref_intel);
      load->src[0] = nir_src_for_ssa(&mm->matrix_cast32->def);
      load->src[1] = nir_src_for_ssa(mm->matrix_offset);
      load->src[2] = nir_src_for_ssa(mm->stride);
   }
   nir_intrinsic_set_matrix_interpretation(load, mm->matrix_interp);
   nir_intrinsic_set_matrix_layout(load, mm->layout);
   nir_intrinsic_set_matmul_m(load, mm->M);
   nir_intrinsic_set_matmul_k(load, mm->K);
   nir_intrinsic_set_tile_m(load, mt);
   nir_intrinsic_set_tile_k(load, kt);
   /* Valid Vulkan cooperative-vector matrix operations guarantee 64-byte
    * alignment for Matrix + MatrixOffset (VUID 10097).  Record the effective
    * tile origin contract so late message selection need not rediscover it
    * from descriptor-derived address SSA.
    */
   nir_intrinsic_set_align_mul(load, 64);
   nir_intrinsic_set_align_offset(load, 0);
   const bool fp8 = mm->matrix_interp == NIR_CVEC_TYPE_FLOAT_E4M3 ||
                    mm->matrix_interp == NIR_CVEC_TYPE_FLOAT_E5M2;
   load->num_components = fp8 ? 2 : 4;
   nir_def_init(&load->instr, &load->def, load->num_components, 32);
   nir_builder_instr_insert(b, &load->instr);
   if (fp8) {
      return nir_decode_cvec_tile_fp8_intel(
         b, &load->def, .matrix_interpretation = mm->matrix_interp);
   }
   return &load->def;
}

static nir_def *
load_bias_element(nir_builder *b, const struct matmul_info *mm, nir_def *m)
{
   nir_def *off =
      nir_iadd(b, mm->bias_offset,
               nir_imul_imm(b, nir_u2uN(b, m, mm->bias_offset->bit_size),
                            cvec_type_size_B(mm->bias_interp)));
   nir_def *raw = load_element_at(b, mm->bias_cast, off, mm->access);

   switch (mm->bias_interp) {
   case NIR_CVEC_TYPE_FLOAT16:
      return nir_f2f32(b, raw);

   case NIR_CVEC_TYPE_FLOAT32:
   case NIR_CVEC_TYPE_SINT32:
      return raw;

   default:
      UNREACHABLE("invalid bias interpretation");
   }
}

static nir_def *
acc_to_result_elem(nir_builder *b, const struct matmul_info *mm, nir_def *acc)
{
   switch (mm->dst.element_base_type) {
   case GLSL_TYPE_FLOAT16:
      return nir_f2f16(b, acc);

   case GLSL_TYPE_FLOAT:
   case GLSL_TYPE_INT:
   case GLSL_TYPE_UINT:
      return acc;

   default:
      UNREACHABLE("invalid cooperative-vector matmul result type");
   }
}

/* Emit all DPAS M tiles and store each one.  When match is non-NULL,
 * only lanes matching the current waterfall leader store the result.
 */
static void
emit_dpas_tiles(nir_builder *b, const struct matmul_info *mm,
                nir_def **b_operand, nir_def *match)
{
   const unsigned n_m_tiles = DIV_ROUND_UP(mm->M, 8);
   const unsigned n_k_tiles = DIV_ROUND_UP(mm->K, matmul_k_tile_width(mm));
   const bool result_is_fp = glsl_base_type_is_float(mm->dst.element_base_type);

   /* Don't have unsigned configurations at the moment. */
   assert(result_is_fp || mm->result_signed);
   const enum glsl_base_type dpas_dst_type =
      result_is_fp ? GLSL_TYPE_FLOAT : GLSL_TYPE_INT;

   /* SINT8 matrix data is signed independently of the result type.  B has
    * already been converted to the signed SINT8 interpretation here.
    */
   const enum glsl_base_type dpas_src_type =
      matmul_is_int8(mm) ? GLSL_TYPE_INT8 : GLSL_TYPE_FLOAT16;

   for (unsigned mt = 0; mt < n_m_tiles; mt++) {
      nir_def *acc;
      if (mm->has_bias) {
         nir_def *comps[8];
         for (unsigned r = 0; r < ARRAY_SIZE(comps); r++) {
            const unsigned m = mt * 8 + r;
            comps[r] = m < mm->M ?
               load_bias_element(b, mm, nir_imm_int(b, m)) :
               nir_imm_int(b, 0);
         }
         acc = nir_vec(b, comps, ARRAY_SIZE(comps));
      } else {
         acc = nir_imm_zero(b, 8, 32);
      }

      for (unsigned kt = 0; kt < n_k_tiles; kt++) {
         acc = nir_dpas_subgroup_intel(b, 32, acc, b_operand[kt],
                              build_a_operand(b, mm, mt, kt),
                              .dest_base_type = dpas_dst_type,
                              .src_base_type = dpas_src_type,
                              .saturate = mm->saturate,
                              .systolic_depth = 8,
                              .repeat_count = 8);
      }

      if (match != NULL)
         nir_push_if(b, match);

      for (unsigned r = 0; r < 8 && mt * 8 + r < mm->M; r++) {
         store_array_element_imm(
            b, mm->dst.deref, mt * 8 + r,
            acc_to_result_elem(b, mm, nir_channel(b, acc, r)));
      }

      if (match != NULL)
         nir_pop_if(b, NULL);
   }
}

/* Rebuild deref using values broadcast from leader, and fold the
 * per-lane equality checks into match.
 */
static nir_deref_instr *
broadcast_deref(nir_builder *b, nir_deref_instr *deref, nir_def *leader,
                nir_def **match)
{
   nir_deref_path path;
   nir_deref_path_init(&path, deref, NULL);

   nir_deref_instr *root = path.path[0];
   nir_deref_instr *nd;
   unsigned first;

   if (root->deref_type == nir_deref_type_cast) {
      /* Scalarize because read_invocation is scalar-only in the backend. */
      nir_def *ptr = root->parent.ssa;
      nir_def *comps[NIR_MAX_VEC_COMPONENTS];

      for (unsigned i = 0; i < ptr->num_components; i++)
         comps[i] = nir_read_invocation(b, nir_channel(b, ptr, i), leader);

      nir_def *bcast = nir_vec(b, comps, ptr->num_components);
      *match = nir_iand(b, *match, nir_ball_iequal(b, ptr, bcast));

      nd = nir_build_deref_cast(b, bcast, root->modes, root->type,
                                root->cast.ptr_stride);
      nd->cast.align_mul = root->cast.align_mul;
      nd->cast.align_offset = root->cast.align_offset;
      first = 1;
   } else {
      assert(root->deref_type == nir_deref_type_var);
      nd = root;
      first = 1;
   }

   for (unsigned i = first; path.path[i] != NULL; i++) {
      nir_deref_instr *d = path.path[i];

      switch (d->deref_type) {
      case nir_deref_type_array:
      case nir_deref_type_ptr_as_array: {
         nir_def *idx = d->arr.index.ssa;

         if (!nir_src_is_const(d->arr.index)) {
            nir_def *bcast = nir_read_invocation(b, idx, leader);
            *match = nir_iand(b, *match, nir_ieq(b, idx, bcast));
            idx = bcast;
         }

         nd = d->deref_type == nir_deref_type_array ?
            nir_build_deref_array(b, nd, idx) :
            nir_build_deref_ptr_as_array(b, nd, idx);
         break;
      }

      case nir_deref_type_cast:
         nd = nir_build_deref_cast(b, &nd->def, d->modes, d->type,
                                   d->cast.ptr_stride);
         nd->cast.align_mul = d->cast.align_mul;
         nd->cast.align_offset = d->cast.align_offset;
         break;

      default:
         nd = nir_build_deref_follower(b, nd, d);
         break;
      }
   }

   nir_deref_path_finish(&path);
   return nd;
}

/* Use a waterfall loop when matrix/bias operands can vary across the
 * subgroup.  B only depends on the per-lane input, so build it once
 * outside the loop.
 */
static void
emit_matmul_dpas(nir_builder *b, const struct matmul_info *mm)
{
   const unsigned n_k_tiles = DIV_ROUND_UP(mm->K, matmul_k_tile_width(mm));
   /* Packed SINT8 can represent four logical K values per cooperative-vector
    * component, so size this from logical K rather than the component limit.
    */
   nir_def **b_operand = ralloc_array(b->shader, nir_def *, n_k_tiles);
   for (unsigned kt = 0; kt < n_k_tiles; kt++)
      b_operand[kt] = build_b_operand(b, mm, kt);

   const bool stride_divergent =
      !nir_def_is_const(mm->stride) && mm->stride->divergent;
   const bool operands_uniform = !stride_divergent &&
      !(mm->access & ACCESS_NON_UNIFORM) &&
      !mm->matrix_offset->divergent &&
      (mm->has_bias ? !mm->bias_offset->divergent : true) &&
      (mm->matrix_raw_ptr ? !mm->matrix_raw_ptr->divergent : true) &&
      (mm->bias_raw_ptr ? !mm->bias_raw_ptr->divergent : true) &&
      (mm->matrix_deref ? !deref_has_divergent_part(mm->matrix_deref) : true) &&
      (mm->bias_deref ? !deref_has_divergent_part(mm->bias_deref) : true);

   if (operands_uniform) {
      struct matmul_info mml = *mm;
      mml.access &= ~ACCESS_NON_UNIFORM;
      emit_dpas_tiles(b, &mml, b_operand, NULL);
      return;
   }

   nir_deref_instr *done_var =
      nir_build_deref_var(b, nir_local_variable_create(
                              b->impl, glsl_bool_type(), "cvec_matmul_done"));
   nir_store_deref(b, done_var, nir_imm_false(b), 0x1);

   nir_loop *loop = nir_push_loop(b);
   {
      nir_def *done = nir_load_deref(b, done_var);
      nir_def *want = nir_ballot(b, 1, 32, nir_inot(b, done));
      nir_break_if(b, nir_ieq_imm(b, want, 0));
      nir_def *leader = nir_find_lsb(b, want);

      struct matmul_info mml = *mm;
      mml.matrix_offset = nir_read_invocation(b, mm->matrix_offset, leader);
      mml.access &= ~ACCESS_NON_UNIFORM;

      nir_def *match = nir_iand(b, nir_inot(b, done),
                                nir_ieq(b, mm->matrix_offset,
                                        mml.matrix_offset));

      if (stride_divergent) {
         mml.stride = nir_read_invocation(b, mm->stride, leader);
         match = nir_iand(b, match, nir_ieq(b, mm->stride, mml.stride));
      }

      if (mm->matrix_deref != NULL) {
         nir_deref_instr *nd =
            broadcast_deref(b, mm->matrix_deref, leader, &match);
         mml.matrix_cast32 =
            nir_build_deref_cast(b, &nd->def, nd->modes,
                                 glsl_uint_type(), 4);
      }

      if (mm->matrix_raw_ptr != NULL) {
         nir_def *ptr = nir_read_invocation(b, mm->matrix_raw_ptr, leader);
         match = nir_iand(b, match, nir_ieq(b, mm->matrix_raw_ptr, ptr));
         mml.matrix_raw_ptr = ptr;
         mml.matrix_cast32 =
            nir_build_deref_cast(b, ptr, nir_var_mem_global,
                                 glsl_uint_type(), 4);
      }

      if (mm->has_bias) {
         const unsigned bias_elem_B = cvec_type_size_B(mm->bias_interp);

         mml.bias_offset = nir_read_invocation(b, mm->bias_offset, leader);
         match = nir_iand(b, match,
                          nir_ieq(b, mm->bias_offset, mml.bias_offset));

         if (mm->bias_deref != NULL) {
            nir_deref_instr *nd =
               broadcast_deref(b, mm->bias_deref, leader, &match);
            mml.bias_cast =
               nir_build_deref_cast(b, &nd->def, nd->modes,
                                    uint_type_for_bits(bias_elem_B * 8),
                                    bias_elem_B);
         }

         if (mm->bias_raw_ptr != NULL) {
            nir_def *ptr = nir_read_invocation(b, mm->bias_raw_ptr, leader);
            match = nir_iand(b, match, nir_ieq(b, mm->bias_raw_ptr, ptr));
            mml.bias_raw_ptr = ptr;
            mml.bias_cast =
               nir_build_deref_cast(b, ptr, nir_var_mem_global,
                                    uint_type_for_bits(bias_elem_B * 8),
                                    bias_elem_B);
         }
      }

      emit_dpas_tiles(b, &mml, b_operand, match);

      nir_store_deref(b, done_var, nir_ior(b, done, match), 0x1);
   }
   nir_pop_loop(b, loop);
}

static void
lower_cvec_matmul(nir_builder *b, nir_intrinsic_instr *intrin)
{
   const bool has_bias = intrin->intrinsic == nir_intrinsic_cvec_matmuladd;

   struct matmul_info mm = {
      .dst = cvec_array_info(nir_src_as_deref(intrin->src[0])),
      .input = cvec_array_info(nir_src_as_deref(intrin->src[1])),
      .matrix_offset = intrin->src[3].ssa,
      .input_interp = nir_intrinsic_input_interpretation(intrin),
      .matrix_interp = nir_intrinsic_matrix_interpretation(intrin),
      .layout = cvec_matrix_layout(
         nir_intrinsic_cvec_matrix_layout(intrin)),
      .K = nir_intrinsic_matmul_k(intrin),
      .saturate = nir_intrinsic_saturate(intrin),
      .access = nir_intrinsic_access(intrin),
   };

   assert(!nir_intrinsic_matrix_transpose(intrin));
   mm.M = mm.dst.components;

   const nir_cmat_signed signed_mask = nir_intrinsic_cmat_signed_mask(intrin);
   mm.input_signed = (signed_mask & NIR_CMAT_B_SIGNED) != 0;
   mm.result_signed = (signed_mask & NIR_CMAT_RESULT_SIGNED) != 0;

   mm.matrix_deref = nir_src_as_deref(intrin->src[2]);
   mm.matrix_cast32 = cast_pointer_deref(
      b, intrin->src[2], glsl_uint_type());
   if (nir_src_as_deref(intrin->src[2]) == NULL)
      mm.matrix_raw_ptr = intrin->src[2].ssa;

   mm.has_bias = has_bias;
   if (has_bias) {
      mm.bias_interp = nir_intrinsic_bias_interpretation(intrin);
      const unsigned bias_elem_B = cvec_type_size_B(mm.bias_interp);
      mm.bias_deref = nir_src_as_deref(intrin->src[4]);
      mm.bias_cast = cast_pointer_deref(
         b, intrin->src[4], uint_type_for_bits(bias_elem_B * 8));
      mm.bias_offset = intrin->src[5].ssa;
      if (nir_src_as_deref(intrin->src[4]) == NULL)
         mm.bias_raw_ptr = intrin->src[4].ssa;
   }

   nir_src stride_src = intrin->src[has_bias ? 6 : 4];
   if (nir_src_is_const(stride_src) && nir_src_as_uint(stride_src) == 0) {
      const unsigned major =
         mm.layout == GLSL_MATRIX_LAYOUT_ROW_MAJOR ? mm.K : mm.M;
      mm.stride = nir_imm_int(b, major * cvec_type_size_B(mm.matrix_interp));
   } else {
      mm.stride = stride_src.ssa;
   }

   emit_matmul_dpas(b, &mm);
}

static bool
is_cvec_intrinsic(nir_intrinsic_op op)
{
   switch (op) {
   case nir_intrinsic_cvec_load:
   case nir_intrinsic_cvec_store:
   case nir_intrinsic_cvec_matmul:
   case nir_intrinsic_cvec_matmuladd:
      return true;
   default:
      return false;
   }
}

static bool
lower_cvec_filter(const nir_instr *instr, const void *data)
{
   if (instr->type != nir_instr_type_intrinsic)
      return false;

   const nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
   return is_cvec_intrinsic(intrin->intrinsic);
}

static nir_def *
lower_cvec_instr(nir_builder *b, nir_instr *instr, void *data)
{
   nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
   switch (intrin->intrinsic) {
   case nir_intrinsic_cvec_load:
   case nir_intrinsic_cvec_store:
      lower_cvec_load_store(b, intrin);
      break;
   case nir_intrinsic_cvec_matmul:
   case nir_intrinsic_cvec_matmuladd:
      lower_cvec_matmul(b, intrin);
      break;
   default:
      UNREACHABLE("invalid cooperative-vector intrinsic");
   }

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

   /* Uniformity helps decide whether DPAS can avoid using the waterfall
    * codepath.
    */
   nir_divergence_analysis(shader);

   progress |= nir_shader_lower_instructions(
      shader, lower_cvec_filter, lower_cvec_instr, NULL);

   return progress;
}
