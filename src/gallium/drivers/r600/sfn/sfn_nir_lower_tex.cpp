/* -*- mesa-c++  -*-
 * Copyright 2022 Collabora LTD
 * Author: Gert Wollny <gert.wollny@collabora.com>
 * SPDX-License-Identifier: MIT
 */

#include "sfn_nir_lower_tex.h"

#include "nir.h"
#include "nir_builder.h"
#include "nir_builtin_builder.h"

static inline nir_def *
evergreen_invert_cubemap_coordinate(nir_builder *const b,
                                    nir_def *const s,
                                    nir_def *const bias,
                                    const unsigned channel)
{
   return nir_fsub(b,
                   nir_imm_float(b, 3.0),
                   nir_fadd(b, s, nir_channel(b, bias, channel)));
}

static inline void
evergreen_gather_cubemap_integer_workaround(nir_builder *const b,
                                            nir_def *const scale,
                                            nir_tex_instr *const tex,
                                            const unsigned coord_index)
{
   auto half_pixel = nir_fmul_imm(b, scale, 0.5);
   auto half_biased =
      nir_fmul_imm(b,
                   scale,
                   0.5 + 3.8828125e-06); // 3.8125e-06 < bias_min <= 3.8828125e-06
   auto s = nir_channel(b, tex->src[coord_index].src.ssa, 0);
   auto t = nir_channel(b, tex->src[coord_index].src.ssa, 1);
   auto gather_face_in = nir_channel(b, tex->src[coord_index].src.ssa, 2);
   auto correction_st = nir_fsub(b, nir_vec2(b, s, t), half_pixel);
   auto correction_src = nir_vec3(b,
                                  nir_channel(b, correction_st, 0),
                                  nir_channel(b, correction_st, 1),
                                  gather_face_in);
   nir_def *output_phi;
   auto guards_min = nir_fadd(b, nir_imm_float(b, 1.0), nir_channel(b, half_pixel, 0));
   auto guards_max = nir_fsub(b, nir_imm_float(b, 2.0), nir_channel(b, half_pixel, 0));
   auto guardt_min = nir_fadd(b, nir_imm_float(b, 1.0), nir_channel(b, half_pixel, 1));
   auto guardt_max = nir_fsub(b, nir_imm_float(b, 2.0), nir_channel(b, half_pixel, 1));

   b->cursor = nir_after_instr(&tex->instr);

   nir_instr *tg4 = nir_instr_clone(b->shader, &tex->instr);
   nir_tex_instr *base_tex = nir_instr_as_tex(tg4);
   nir_builder_instr_insert(b, tg4);
   nir_src_rewrite(&base_tex->src[coord_index].src, correction_src);

   nir_def *condition_side[4] = {
      nir_flt(b, guards_max, s),
      nir_flt(b, guardt_max, t),
      nir_flt(b, s, guards_min),
      nir_flt(b, t, guardt_min),
   };
   nir_def *side = nir_imm_int(b, 4);
   nir_if *if_exists;

   for (unsigned k = 0; k < ARRAY_SIZE(condition_side); k++) {
      nir_def *side_local;
      if (!k)
         if_exists = nir_push_if(b, condition_side[k]);
      else
         nir_push_if(b, condition_side[k]);
      side_local = nir_imm_int(b, k);
      nir_push_else(b, nullptr);
      nir_pop_if(b, nullptr);
      side = nir_if_phi(b, side_local, side);
   }

   {
      nir_def *gather = nir_undef(b, 4, 32);

      nir_push_if(b, nir_ine(b, side, nir_imm_int(b, 4)));

      {
         /* face_out (0 -> 5)
          * coordinate transformation index (0 -> 3)
          * swizzle index (0 -> 13)
          * comment: { side face_in { swizzles } */
         static const uint16_t gather_array[] = {
            5 | (3 << 3) | (4 << 5),  // 0 0 { 0, 4, 7, 3, }
            3 | (0 << 3) | (12 << 5), // 1 0 { 6, 5, 2, 3, }
            4 | (3 << 3) | (9 << 5),  // 2 0 { 5, 1, 2, 6, }
            2 | (1 << 3) | (2 << 5),  // 3 0 { 0, 1, 6, 5, }
            4 | (3 << 3) | (4 << 5),  // 0 1 { 0, 4, 7, 3, }
            3 | (1 << 3) | (8 << 5),  // 1 1 { 4, 7, 2, 3, }
            5 | (3 << 3) | (9 << 5),  // 2 1 { 5, 1, 2, 6, }
            2 | (0 << 3) | (0 << 5),  // 3 1 { 0, 1, 4, 7, }
            0 | (1 << 3) | (6 << 5),  // 0 2 { 0, 7, 6, 3, }
            4 | (2 << 3) | (13 << 5), // 1 2 { 7, 6, 2, 3, }
            1 | (0 << 3) | (11 << 5), // 2 2 { 6, 1, 2, 7, }
            5 | (3 << 3) | (3 << 5),  // 3 2 { 0, 1, 7, 6, }
            0 | (0 << 3) | (5 << 5),  // 0 3 { 0, 5, 4, 3, }
            5 | (3 << 3) | (10 << 5), // 1 3 { 5, 4, 2, 3, }
            1 | (1 << 3) | (7 << 5),  // 2 3 { 4, 1, 2, 5, }
            4 | (2 << 3) | (1 << 5),  // 3 3 { 0, 1, 5, 4, }
            0 | (3 << 3) | (4 << 5),  // 0 4 { 0, 4, 7, 3, }
            3 | (2 << 3) | (13 << 5), // 1 4 { 7, 6, 2, 3, }
            1 | (3 << 3) | (9 << 5),  // 2 4 { 5, 1, 2, 6, }
            2 | (2 << 3) | (1 << 5),  // 3 4 { 0, 1, 5, 4, }
            1 | (3 << 3) | (4 << 5),  // 0 5 { 0, 4, 7, 3, }
            3 | (3 << 3) | (10 << 5), // 1 5 { 5, 4, 2, 3, }
            0 | (3 << 3) | (9 << 5),  // 2 5 { 5, 1, 2, 6, }
            2 | (3 << 3) | (3 << 5),  // 3 5 { 0, 1, 7, 6, }
         };
         nir_def *gather_array_offset =
            nir_iadd(b, side, nir_ishl_imm(b, nir_f2i32(b, gather_face_in), 2));

         assert(ARRAY_SIZE(gather_array) == 24);

         nir_variable *gather_value_var = nir_local_variable_create(
            b->impl,
            glsl_array_type(glsl_uint_type(), ARRAY_SIZE(gather_array), 0),
            "gather_cubemap_workaround_array");
         nir_deref_instr *gather_deref = nir_build_deref_var(b, gather_value_var);
         for (unsigned k = 0; k < ARRAY_SIZE(gather_array); k += 3)
            nir_store_deref(b,
                            nir_build_deref_array_imm(b, gather_deref, k / 3),
                            nir_imm_int(b,
                                        (((uint32_t)gather_array[k + 0]) << 0) |
                                           (((uint32_t)gather_array[k + 1]) << 9) |
                                           (((uint32_t)gather_array[k + 2]) << 18)),
                            1);
         nir_def *gather_array_offset_div3 =
            nir_umul_high(b,
                          gather_array_offset,
                          nir_imm_int(b, (uint32_t)((1UL << 32) / 3UL + 1UL)));
         nir_def *gather_array_offset_mod3 =
            nir_isub(b,
                     gather_array_offset,
                     nir_imul_imm(b, gather_array_offset_div3, 3));
         nir_def *gather_value_raw = nir_load_deref(
            b,
            nir_build_deref_array(b, gather_deref, gather_array_offset_div3));
         nir_def *gather_value =
            nir_ushr(b, gather_value_raw, nir_imul_imm(b, gather_array_offset_mod3, 9));

         nir_def *gather_face_out = nir_i2f32(b, nir_iand_imm(b, gather_value, 7));
         nir_def *gather_coord_index =
            nir_iand_imm(b, nir_ushr_imm(b, gather_value, 3), 3);
         nir_def *gather_swizzle_index =
            nir_iand_imm(b, nir_ushr_imm(b, gather_value, 5), 15);

         nir_def *new_coord = nir_undef(b, 3, 32);
         for (unsigned k = 0; k < 4; k++) {
            nir_def *new_coord_local;
            nir_push_if(b, nir_ieq(b, gather_coord_index, nir_imm_int(b, k)));
            switch (k) {
            case 0:
               new_coord_local = nir_vec3(b,
                                          nir_fsub(b, t, nir_channel(b, half_pixel, 0)),
                                          nir_fsub(b, s, nir_channel(b, half_pixel, 1)),
                                          gather_face_out);
               break;
            case 1:
               new_coord_local =
                  nir_vec3(b,
                           evergreen_invert_cubemap_coordinate(b, t, half_biased, 0),
                           evergreen_invert_cubemap_coordinate(b, s, half_biased, 1),
                           gather_face_out);
               break;
            case 2:
               new_coord_local =
                  nir_vec3(b,
                           nir_channel(b, correction_src, 0),
                           evergreen_invert_cubemap_coordinate(b, t, half_biased, 1),
                           gather_face_out);
               break;
            case 3:
               new_coord_local =
                  nir_vec3(b,
                           evergreen_invert_cubemap_coordinate(b, s, half_biased, 0),
                           nir_channel(b, correction_src, 1),
                           gather_face_out);
               break;
            }
            nir_push_else(b, nullptr);
            nir_pop_if(b, nullptr);
            new_coord = nir_if_phi(b, new_coord_local, new_coord);
         }

         nir_instr *new_tg4 = nir_instr_clone(b->shader, &tex->instr);
         nir_tex_instr *new_tex = nir_instr_as_tex(new_tg4);
         nir_builder_instr_insert(b, new_tg4);
         nir_src_rewrite(&new_tex->src[coord_index].src, new_coord);

         for (unsigned k = 0; k < 14; k++) {
            nir_def *gather_local;
            nir_push_if(b, nir_ieq(b, gather_swizzle_index, nir_imm_int(b, k)));
            switch (k) {
            case 0:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &base_tex->def, 0),
                                       nir_channel(b, &base_tex->def, 1),
                                       nir_channel(b, &new_tex->def, 0),
                                       nir_channel(b, &new_tex->def, 3));
               break;
            case 1:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &base_tex->def, 0),
                                       nir_channel(b, &base_tex->def, 1),
                                       nir_channel(b, &new_tex->def, 1),
                                       nir_channel(b, &new_tex->def, 0));
               break;
            case 2:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &base_tex->def, 0),
                                       nir_channel(b, &base_tex->def, 1),
                                       nir_channel(b, &new_tex->def, 2),
                                       nir_channel(b, &new_tex->def, 1));
               break;
            case 3:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &base_tex->def, 0),
                                       nir_channel(b, &base_tex->def, 1),
                                       nir_channel(b, &new_tex->def, 3),
                                       nir_channel(b, &new_tex->def, 2));
               break;
            case 4:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &base_tex->def, 0),
                                       nir_channel(b, &new_tex->def, 0),
                                       nir_channel(b, &new_tex->def, 3),
                                       nir_channel(b, &base_tex->def, 3));
               break;
            case 5:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &base_tex->def, 0),
                                       nir_channel(b, &new_tex->def, 1),
                                       nir_channel(b, &new_tex->def, 0),
                                       nir_channel(b, &base_tex->def, 3));
               break;
            case 6:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &base_tex->def, 0),
                                       nir_channel(b, &new_tex->def, 3),
                                       nir_channel(b, &new_tex->def, 2),
                                       nir_channel(b, &base_tex->def, 3));
               break;
            case 7:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &new_tex->def, 0),
                                       nir_channel(b, &base_tex->def, 1),
                                       nir_channel(b, &base_tex->def, 2),
                                       nir_channel(b, &new_tex->def, 1));
               break;
            case 8:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &new_tex->def, 0),
                                       nir_channel(b, &new_tex->def, 3),
                                       nir_channel(b, &base_tex->def, 2),
                                       nir_channel(b, &base_tex->def, 3));
               break;
            case 9:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &new_tex->def, 1),
                                       nir_channel(b, &base_tex->def, 1),
                                       nir_channel(b, &base_tex->def, 2),
                                       nir_channel(b, &new_tex->def, 2));
               break;
            case 10:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &new_tex->def, 1),
                                       nir_channel(b, &new_tex->def, 0),
                                       nir_channel(b, &base_tex->def, 2),
                                       nir_channel(b, &base_tex->def, 3));
               break;
            case 11:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &new_tex->def, 2),
                                       nir_channel(b, &base_tex->def, 1),
                                       nir_channel(b, &base_tex->def, 2),
                                       nir_channel(b, &new_tex->def, 3));
               break;
            case 12:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &new_tex->def, 2),
                                       nir_channel(b, &new_tex->def, 1),
                                       nir_channel(b, &base_tex->def, 2),
                                       nir_channel(b, &base_tex->def, 3));
               break;
            case 13:
               gather_local = nir_vec4(b,
                                       nir_channel(b, &new_tex->def, 3),
                                       nir_channel(b, &new_tex->def, 2),
                                       nir_channel(b, &base_tex->def, 2),
                                       nir_channel(b, &base_tex->def, 3));
               break;
            }
            nir_push_else(b, nullptr);
            nir_pop_if(b, nullptr);
            gather = nir_if_phi(b, gather_local, gather);
         }
      }
      nir_push_else(b, nullptr);
      nir_pop_if(b, nullptr);
      output_phi = nir_if_phi(b, gather, &base_tex->def);
   }

   nir_def_rewrite_uses(&tex->def, output_phi);

   nir_cf_list cf_list;
   nir_cf_extract(&cf_list, nir_before_instr(&tex->instr), nir_after_instr(&tex->instr));
   nir_cf_reinsert(&cf_list, nir_before_block(nir_if_first_then_block(if_exists)));

   nir_instr_remove(&tex->instr);
}

static bool
lower_coord_shift_normalized(nir_builder *b, nir_tex_instr *tex)
{
   b->cursor = nir_before_instr(&tex->instr);

   nir_def *size = nir_i2f32(b, nir_get_texture_size(b, tex));
   nir_def *scale = nir_frcp(b, size);

   int coord_index = nir_tex_instr_src_index(tex, nir_tex_src_coord);
   if (unlikely(tex->array_is_lowered_cube)) {
      evergreen_gather_cubemap_integer_workaround(b, scale, tex, coord_index);
   } else {
      nir_def *corr =
         nir_fadd(b, nir_fmul_imm(b, scale, -0.5f), tex->src[coord_index].src.ssa);
      nir_src_rewrite(&tex->src[coord_index].src, corr);
   }

   return true;
}

static bool
lower_coord_shift_unnormalized(nir_builder *b, nir_tex_instr *tex)
{
   b->cursor = nir_before_instr(&tex->instr);
   int coord_index = nir_tex_instr_src_index(tex, nir_tex_src_coord);
   nir_def *corr = nullptr;
   if (unlikely(tex->array_is_lowered_cube)) {
      auto corr2 = nir_fadd_imm(b,
                                nir_trim_vector(b, tex->src[coord_index].src.ssa, 2),
                                -0.5f);
      corr = nir_vec3(b,
                      nir_channel(b, corr2, 0),
                      nir_channel(b, corr2, 1),
                      nir_channel(b, tex->src[coord_index].src.ssa, 2));
   } else {
      corr = nir_fadd_imm(b, tex->src[coord_index].src.ssa, -0.5f);
   }
   nir_src_rewrite(&tex->src[coord_index].src, corr);
   return true;
}

static bool
r600_nir_lower_int_tg4_impl(nir_function_impl *impl)
{
   nir_builder b = nir_builder_create(impl);

   bool progress = false;
   nir_foreach_block(block, impl)
   {
      nir_foreach_instr_safe(instr, block)
      {
         if (instr->type == nir_instr_type_tex) {
            nir_tex_instr *tex = nir_instr_as_tex(instr);
            if (tex->op == nir_texop_tg4 && tex->sampler_dim != GLSL_SAMPLER_DIM_CUBE &&
                nir_tex_instr_src_index(tex, nir_tex_src_backend1) < 0) {
               if (nir_alu_type_get_base_type(tex->dest_type) != nir_type_float) {
                  if (tex->sampler_dim != GLSL_SAMPLER_DIM_RECT)
                     lower_coord_shift_normalized(&b, tex);
                  else
                     lower_coord_shift_unnormalized(&b, tex);
                  progress = true;
               }
            }
         }
      }
   }
   return nir_progress(progress, impl, nir_metadata_control_flow);
}

/*
 * This lowering pass works around a bug in r600 when doing TG4 from
 * integral valued samplers.

 * Gather4 should follow the same rules as bilinear filtering, but the hardware
 * incorrectly forces nearest filtering if the texture format is integer.
 * The only effect it has on Gather4, which always returns 4 texels for
 * bilinear filtering, is that the final coordinates are off by 0.5 of
 * the texel size.
*/

bool
r600_nir_lower_int_tg4(nir_shader *shader)
{
   bool progress = false;
   bool need_lowering = false;

   nir_foreach_uniform_variable(var, shader)
   {
      if (glsl_type_is_sampler(var->type)) {
         if (glsl_base_type_is_integer(var->type->sampled_type)) {
            need_lowering = true;
         }
      }
   }

   if (need_lowering) {
      nir_foreach_function_impl(impl, shader)
      {
         if (r600_nir_lower_int_tg4_impl(impl))
            progress = true;
      }
   }

   return progress;
}

static bool
lower_txl_txf_array_or_cube(nir_builder *b, nir_tex_instr *tex)
{
   assert(tex->op == nir_texop_txb || tex->op == nir_texop_txl);
   assert(nir_tex_instr_src_index(tex, nir_tex_src_ddx) < 0);
   assert(nir_tex_instr_src_index(tex, nir_tex_src_ddy) < 0);

   b->cursor = nir_before_instr(&tex->instr);

   int lod_idx = nir_tex_instr_src_index(tex, nir_tex_src_lod);
   int bias_idx = nir_tex_instr_src_index(tex, nir_tex_src_bias);
   int min_lod_idx = nir_tex_instr_src_index(tex, nir_tex_src_min_lod);
   assert(lod_idx >= 0 || bias_idx >= 0);

   /* Check if sample_lz or sample_c_lz could handle this */
   if (unlikely(lod_idx >= 0 && bias_idx < 0 && min_lod_idx < 0 &&
                nir_src_is_const(tex->src[lod_idx].src) &&
                nir_src_as_uint(tex->src[lod_idx].src) == 0))
      return false;

   nir_def *size = nir_i2f32(b, nir_get_texture_size(b, tex));
   nir_def *lod = (lod_idx >= 0) ? tex->src[lod_idx].src.ssa
                                     : nir_get_texture_lod(b, tex);

   if (bias_idx >= 0)
      lod = nir_fadd(b, lod, tex->src[bias_idx].src.ssa);

   if (min_lod_idx >= 0)
      lod = nir_fmax(b, lod, tex->src[min_lod_idx].src.ssa);

   if (unlikely(tex->sampler_dim == GLSL_SAMPLER_DIM_2D && tex->is_shadow &&
                tex->is_array))
      lod = nir_fadd(b, lod, nir_imm_float(b, -1.0));

   /* max lod? */

   nir_def *lambda_exp = nir_fexp2(b, lod);
   nir_def *scale = NULL;

   if (tex->sampler_dim == GLSL_SAMPLER_DIM_CUBE) {
      unsigned int swizzle[NIR_MAX_VEC_COMPONENTS] = {0, 0, 0, 0};
      scale = nir_frcp(b, nir_channels(b, size, 1));
      scale = nir_swizzle(b, scale, swizzle, 3);
   } else if (tex->is_array) {
      int cmp_mask = (1 << (size->num_components - 1)) - 1;
      scale = nir_frcp(b, nir_channels(b, size, (nir_component_mask_t)cmp_mask));
   }

   nir_def *grad = nir_fmul(b, lambda_exp, scale);

   if (lod_idx >= 0)
      nir_tex_instr_remove_src(tex, lod_idx);
   if (bias_idx >= 0)
      nir_tex_instr_remove_src(tex, bias_idx);
   if (min_lod_idx >= 0)
      nir_tex_instr_remove_src(tex, min_lod_idx);
   nir_tex_instr_add_src(tex, nir_tex_src_ddx, grad);
   nir_tex_instr_add_src(tex, nir_tex_src_ddy, grad);

   tex->op = nir_texop_txd;
   return true;
}

static bool
r600_nir_lower_txl_txf_array_or_cube_impl(nir_function_impl *impl)
{
   nir_builder b = nir_builder_create(impl);

   bool progress = false;
   nir_foreach_block(block, impl)
   {
      nir_foreach_instr_safe(instr, block)
      {
         if (instr->type == nir_instr_type_tex) {
            nir_tex_instr *tex = nir_instr_as_tex(instr);

            if (tex->is_shadow &&
                (tex->op == nir_texop_txl || tex->op == nir_texop_txb) &&
                (tex->is_array || tex->sampler_dim == GLSL_SAMPLER_DIM_CUBE))
               progress |= lower_txl_txf_array_or_cube(&b, tex);
         }
      }
   }
   return nir_progress(progress, impl, nir_metadata_control_flow);
}

bool
r600_nir_lower_txl_txf_array_or_cube(nir_shader *shader)
{
   bool progress = false;
   nir_foreach_function_impl(impl, shader)
   {
      if (r600_nir_lower_txl_txf_array_or_cube_impl(impl))
         progress = true;
   }
   return progress;
}

static bool
r600_nir_lower_cube_to_2darray_filer(const nir_instr *instr, const void *_options)
{
   if (instr->type != nir_instr_type_tex)
      return false;

   auto tex = nir_instr_as_tex(instr);
   if (tex->sampler_dim != GLSL_SAMPLER_DIM_CUBE)
      return false;

   switch (tex->op) {
   case nir_texop_tex:
   case nir_texop_txb:
   case nir_texop_txf:
   case nir_texop_txl:
   case nir_texop_lod:
   case nir_texop_tg4:
   case nir_texop_txd:
      return true;
   default:
      return false;
   }
}

static nir_def *
r600_nir_lower_cube_to_2darray_impl(nir_builder *b, nir_instr *instr, void *_options)
{
   b->cursor = nir_before_instr(instr);

   auto tex = nir_instr_as_tex(instr);
   int coord_idx = nir_tex_instr_src_index(tex, nir_tex_src_coord);
   assert(coord_idx >= 0);

   auto cubed = nir_cube_amd(b,
                             nir_trim_vector(b, tex->src[coord_idx].src.ssa, 3));
   auto xy = nir_fmad(b,
                      nir_vec2(b, nir_channel(b, cubed, 1), nir_channel(b, cubed, 0)),
                      nir_frcp(b, nir_fabs(b, nir_channel(b, cubed, 2))),
                      nir_imm_float(b, 1.5));

   nir_def *z = nir_channel(b, cubed, 3);
   if (tex->is_array && tex->op != nir_texop_lod) {
      auto slice = nir_fround_even(b, nir_channel(b, tex->src[coord_idx].src.ssa, 3));
      z =
         nir_fmad(b, nir_fmax(b, slice, nir_imm_float(b, 0.0)), nir_imm_float(b, 8.0), z);
   }

   if (tex->op == nir_texop_txd) {
      int ddx_idx = nir_tex_instr_src_index(tex, nir_tex_src_ddx);
      nir_src_rewrite(&tex->src[ddx_idx].src,
                      nir_fmul_imm(b, tex->src[ddx_idx].src.ssa, 0.5));

      int ddy_idx = nir_tex_instr_src_index(tex, nir_tex_src_ddy);
      nir_src_rewrite(&tex->src[ddy_idx].src,
                      nir_fmul_imm(b, tex->src[ddy_idx].src.ssa, 0.5));
   }

   auto new_coord = nir_vec3(b, nir_channel(b, xy, 0), nir_channel(b, xy, 1), z);
   nir_src_rewrite(&tex->src[coord_idx].src, new_coord);
   tex->sampler_dim = GLSL_SAMPLER_DIM_2D;
   tex->is_array = true;
   tex->array_is_lowered_cube = true;

   tex->coord_components = 3;

   return NIR_LOWER_INSTR_PROGRESS;
}

bool
r600_nir_lower_cube_to_2darray(nir_shader *shader)
{
   return nir_shader_lower_instructions(shader,
                                        r600_nir_lower_cube_to_2darray_filer,
                                        r600_nir_lower_cube_to_2darray_impl,
                                        nullptr);
}
