/*
 * Copyright 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "intel_nir.h"

#include "nir_builder.h"
#include "compiler/glsl_types.h"
#include "util/u_math.h"

static bool
cvec_tile_info(const nir_intrinsic_instr *intrin,
               unsigned *elem_bytes,
               unsigned *k_tile_width)
{
   switch (nir_intrinsic_matrix_interpretation(intrin)) {
   case NIR_CVEC_TYPE_FLOAT16:
      *elem_bytes = 2;
      *k_tile_width = 16;
      return true;
   case NIR_CVEC_TYPE_SINT8:
      *elem_bytes = 1;
      *k_tile_width = 32;
      return true;
   case NIR_CVEC_TYPE_FLOAT_E4M3:
   case NIR_CVEC_TYPE_FLOAT_E5M2:
      *elem_bytes = 1;
      *k_tile_width = 16;
      return true;
   default:
      return false;
   }
}

static nir_def *
load_cvec_tile_address(nir_builder *b, nir_intrinsic_instr *intrin)
{
   const unsigned mt = nir_intrinsic_tile_m(intrin);

   nir_def *base = intrin->src[0].ssa;
   nir_def *stride = intrin->src[1].ssa;

   assert(base->bit_size == 64 && stride->bit_size == 64);

   if (mt == 0)
      return base;

   return nir_iadd(b, base, nir_imul_imm(b, stride, mt * 8));
}

static bool
replace_with_block_load(nir_builder *b, nir_intrinsic_instr *intrin,
                        nir_def *addr)
{
   nir_intrinsic_instr *load = nir_intrinsic_instr_create(
      b->shader, nir_intrinsic_load_cvec_tile_block_global_intel);
   load->src[0] = nir_src_for_ssa(addr);
   nir_intrinsic_set_access(load,
                            ACCESS_NON_WRITEABLE | ACCESS_CAN_REORDER);
   nir_intrinsic_set_align_mul(load, 4);
   nir_intrinsic_set_align_offset(load, 0);
   load->num_components = intrin->def.num_components;
   nir_def_init(&load->instr, &load->def, intrin->def.num_components,
                intrin->def.bit_size);
   nir_builder_instr_insert(b, &load->instr);

   nir_def_rewrite_uses(&intrin->def, &load->def);
   nir_instr_remove(&intrin->instr);
   return true;
}

static bool
fold_gather_tile_origin(nir_builder *b, nir_intrinsic_instr *intrin,
                        unsigned elem_bytes, unsigned k_tile_width)
{
   const bool column_major =
      nir_intrinsic_matrix_layout(intrin) == GLSL_MATRIX_LAYOUT_COLUMN_MAJOR;
   const unsigned M = nir_intrinsic_matmul_m(intrin);
   const unsigned K = nir_intrinsic_matmul_k(intrin);
   const unsigned mt = nir_intrinsic_tile_m(intrin);
   const unsigned kt = nir_intrinsic_tile_k(intrin);

   if (mt == 0 && kt == 0 && M <= 8 && K <= k_tile_width)
      return false;

   assert(mt * 8 < M && kt * k_tile_width < K);
   const unsigned rows = MIN2(8, M - mt * 8);
   const unsigned cols = MIN2(k_tile_width, K - kt * k_tile_width);
   const unsigned major_offset = column_major ? kt * k_tile_width : mt * 8;
   const uint64_t minor_bytes =
      (uint64_t)(column_major ? mt * 8 : kt * k_tile_width) * elem_bytes;

   b->cursor = nir_before_instr(&intrin->instr);
   nir_def *base = intrin->src[0].ssa;
   nir_def *stride = intrin->src[1].ssa;
   assert(base->bit_size == 64 && stride->bit_size == 64);

   if (major_offset != 0)
      base = nir_iadd(b, base, nir_imul_imm(b, stride, major_offset));
   if (minor_bytes != 0)
      base = nir_iadd_imm(b, base, minor_bytes);

   nir_src_rewrite(&intrin->src[0], base);
   nir_intrinsic_set_matmul_m(intrin, rows);
   nir_intrinsic_set_matmul_k(intrin, cols);
   nir_intrinsic_set_tile_m(intrin, 0);
   nir_intrinsic_set_tile_k(intrin, 0);
   if (major_offset != 0 || minor_bytes != 0) {
      nir_intrinsic_set_align_mul(intrin, 1);
      nir_intrinsic_set_align_offset(intrin, 0);
   }
   return true;
}

static bool
opt_cvec_tile_instr(nir_builder *b, nir_instr *instr, void *data)
{
   if (instr->type != nir_instr_type_intrinsic)
      return false;

   nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
   if (intrin->intrinsic != nir_intrinsic_load_cvec_tile_global_intel)
      return false;

   unsigned elem_bytes, k_tile_width;
   if (!cvec_tile_info(intrin, &elem_bytes, &k_tile_width))
      return false;

   const unsigned M = nir_intrinsic_matmul_m(intrin);
   const unsigned K = nir_intrinsic_matmul_k(intrin);
   const unsigned kt = nir_intrinsic_tile_k(intrin);

   if (kt * k_tile_width >= K)
      return false;

   const bool column_major =
      nir_intrinsic_matrix_layout(intrin) == GLSL_MATRIX_LAYOUT_COLUMN_MAJOR;

   if (!column_major && nir_src_is_const(intrin->src[1])) {
      const uint64_t stride_bytes = nir_src_as_uint(intrin->src[1]);

      if (M % 8 == 0 && K == k_tile_width &&
          stride_bytes == k_tile_width * elem_bytes) {
         b->cursor = nir_before_instr(instr);
         nir_def *addr = load_cvec_tile_address(b, intrin);
         return replace_with_block_load(b, intrin, addr);
      }
   }

   /* Fold the tile origin into the base address in NIR so backends only deal
    * with intra-tile offsets and brw_nir_lower_int64 handles 64-bit multiplies.
    */
   return fold_gather_tile_origin(b, intrin, elem_bytes, k_tile_width);
}

bool
intel_nir_opt_cvec_tile_loads(nir_shader *shader)
{
   return nir_shader_instructions_pass(shader, opt_cvec_tile_instr,
                                       nir_metadata_control_flow, NULL);
}
