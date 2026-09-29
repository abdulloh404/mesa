/*
 * Copyright 2026 Collabora Ltd.
 * Copyright 2026 Arm Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#include "nir_blit_helpers.h"

#include "pipe/p_context.h"
#include "pipe/p_screen.h"

#include "nir/nir_builder.h"
#include "nir/pipe_nir.h"

#include "util/u_resource.h"

void *
nir_make_color_blit_frag_shader(struct pipe_context *pipe,
                                enum pipe_texture_target target,
                                nir_alu_type stype,
                                nir_alu_type dtype,
                                bool use_txf,
                                enum glsl_interp_mode interpolation)
{
   assert((stype == nir_type_float32) == (dtype == nir_type_float32));

   /* seems no driver uses this for PIPE_BUFFER */
   assert(target != PIPE_BUFFER);

   static const enum glsl_sampler_dim dim[] = {
      [PIPE_TEXTURE_1D]         = GLSL_SAMPLER_DIM_1D,
      [PIPE_TEXTURE_2D]         = GLSL_SAMPLER_DIM_2D,
      [PIPE_TEXTURE_3D]         = GLSL_SAMPLER_DIM_3D,
      [PIPE_TEXTURE_CUBE]       = GLSL_SAMPLER_DIM_CUBE,
      [PIPE_TEXTURE_RECT]       = GLSL_SAMPLER_DIM_RECT,
      [PIPE_TEXTURE_1D_ARRAY]   = GLSL_SAMPLER_DIM_1D,
      [PIPE_TEXTURE_2D_ARRAY]   = GLSL_SAMPLER_DIM_2D,
      [PIPE_TEXTURE_CUBE_ARRAY] = GLSL_SAMPLER_DIM_CUBE,
   };

   const nir_shader_compiler_options *options =
      pipe->screen->nir_options[MESA_SHADER_FRAGMENT];

   nir_builder b =
      nir_builder_init_simple_shader(MESA_SHADER_FRAGMENT, options,
                                     "blit_frag");

   b.shader->info.separate_shader = true;
   b.shader->info.fs.untyped_color_outputs = true;

   unsigned coord_components =
      glsl_get_sampler_dim_coordinate_components(dim[target]) +
      util_texture_is_array(target);

   nir_variable *in_var =
      nir_create_variable_with_location(b.shader, nir_var_shader_in,
                                        VARYING_SLOT_VAR0, glsl_vec4_type());
   in_var->data.interpolation = interpolation;

   b.shader->info.inputs_read = VARYING_BIT_VAR(0);

   nir_deref_instr *in_deref = nir_build_deref_var(&b, in_var);
   nir_def *coord = nir_load_deref(&b, in_deref);

   const struct glsl_type *sampler_type =
      glsl_sampler_type(dim[target], false,
                        util_texture_is_array(target),
                        nir_get_glsl_base_type_for_nir_type(stype));

   nir_variable *tex_var = nir_variable_create(b.shader, nir_var_uniform,
                                               sampler_type, "sampler");
   tex_var->data.binding = 0;
   tex_var->data.explicit_binding = true;

   BITSET_SET(b.shader->info.textures_used, 0);
   BITSET_SET(b.shader->info.samplers_used, 0);
   b.shader->info.num_textures = 1;

   nir_deref_instr *tex_deref = nir_build_deref_var(&b, tex_var);

   nir_def *result;
   if (use_txf) {
      BITSET_SET(b.shader->info.textures_used_by_txf, 0);

      coord = nir_f2i32(&b, coord);
      nir_def *lod = nir_channel(&b, coord, 3);
      coord = nir_channels(&b, coord, BITFIELD_MASK(coord_components));
      result = nir_txf(&b, coord, .texture_deref = tex_deref,
                                  .lod = lod,
                                  .dim = dim[target],
                                  .is_array = util_texture_is_array(target),
                                  .dest_type = stype);
   } else {
      coord = nir_channels(&b, coord, BITFIELD_MASK(coord_components));
      result = nir_tex(&b, coord, .texture_deref = tex_deref,
                                  .sampler_deref = tex_deref,
                                  .dim = dim[target],
                                  .is_array = util_texture_is_array(target),
                                  .dest_type = stype);
   }

   if (stype != dtype) {
      if (stype == nir_type_int32) {
         assert(dtype == nir_type_uint32);
         result = nir_imax_imm(&b, result, 0);
      } else {
         assert(stype == nir_type_uint32);
         assert(dtype == nir_type_int32);

         result = nir_umin_imm(&b, result, (1u << 31) - 1);
      }
   }

   nir_variable *out_var =
      nir_create_variable_with_location(b.shader, nir_var_shader_out,
                                        FRAG_RESULT_DATA0, glsl_vec4_type());
   b.shader->info.outputs_written = BITFIELD64_BIT(FRAG_RESULT_DATA0);

   nir_deref_instr *out_deref = nir_build_deref_var(&b, out_var);
   nir_store_deref(&b, out_deref, result,
                   nir_component_mask(result->num_components));

   nir_validate_shader(b.shader, "after generating blit-shader");

   if (options->lower_uniforms_to_ubo)
      NIR_PASS(_, b.shader, nir_lower_uniforms_to_ubo, false,
               !pipe->screen->shader_caps[MESA_SHADER_FRAGMENT].integers);

   if (target == PIPE_TEXTURE_RECT && !pipe->screen->caps.texrect) {
      const struct nir_lower_tex_options opts = { .lower_rect = true, };
      NIR_PASS(_, b.shader, nir_lower_tex, &opts);
   }

   if (!pipe->screen->caps.nir_samplers_as_deref)
      NIR_PASS(_, b.shader, nir_lower_samplers);

   if (pipe->screen->finalize_nir)
      pipe->screen->finalize_nir(pipe->screen, b.shader, true);

   return pipe_shader_from_nir(pipe, b.shader);
}

void *
nir_create_layered_clear_shader(struct pipe_context *pipe)
{
   const nir_shader_compiler_options *options =
      pipe->screen->nir_options[MESA_SHADER_GEOMETRY];

   nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_GEOMETRY,
                                                  options,
                                                  "gs layered clear");

   nir_shader *nir = b.shader;
   nir->info.separate_shader = true;
   nir->info.gs.input_primitive = MESA_PRIM_TRIANGLES;
   nir->info.gs.output_primitive = MESA_PRIM_TRIANGLE_STRIP;
   nir->info.gs.vertices_in = 3;
   nir->info.gs.vertices_out = 3;
   nir->info.gs.invocations = 1;
   nir->info.gs.active_stream_mask = 1;

   const glsl_type *vec4 = glsl_vec4_type();
   const glsl_type *vec4_array = glsl_array_type(vec4, 0, 0);
   const glsl_type *int_array = glsl_array_type(glsl_int_type(), 0, 0);
   nir_variable *in_pos =
      nir_create_variable_with_location(b.shader, nir_var_shader_in,
                                        VARYING_SLOT_POS, vec4_array);
   nir_variable *in0 = nir_create_variable_with_location(b.shader, nir_var_shader_in,
                                                         VARYING_SLOT_VAR0, vec4_array);
   nir_variable *in1 = nir_create_variable_with_location(b.shader, nir_var_shader_in,
                                                         VARYING_SLOT_VAR1, int_array);

   nir_variable *out_pos = nir_create_variable_with_location(b.shader, nir_var_shader_out,
                                                             VARYING_SLOT_POS, vec4);
   nir_variable *out0 = nir_create_variable_with_location(b.shader, nir_var_shader_out,
                                                          VARYING_SLOT_VAR0, vec4);
   nir_variable *out1 = nir_create_variable_with_location(b.shader, nir_var_shader_out,
                                                          VARYING_SLOT_LAYER, glsl_int_type());

   for (int i = 0; i < 3; ++i) {
      nir_deref_instr *in_pos_i =
         nir_build_deref_array_imm(&b, nir_build_deref_var(&b, in_pos), i);
      nir_copy_deref(&b, nir_build_deref_var(&b, out_pos), in_pos_i);
      nir_deref_instr *in0_i =
         nir_build_deref_array_imm(&b, nir_build_deref_var(&b, in0), i);
      nir_copy_deref(&b, nir_build_deref_var(&b, out0), in0_i);
      nir_deref_instr *in1_i =
         nir_build_deref_array_imm(&b, nir_build_deref_var(&b, in1), i);
      nir_copy_deref(&b, nir_build_deref_var(&b, out1), in1_i);

      nir_emit_vertex(&b, 0);
   }

   nir_end_primitive(&b, 0);
   nir_validate_shader(nir, "after creating layered clear shader");

   NIR_PASS(_, nir, nir_lower_var_copies);

   nir_shader_gather_info(nir, nir_shader_get_entrypoint(nir));

   if (pipe->screen->finalize_nir)
      pipe->screen->finalize_nir(pipe->screen, b.shader, true);

   return pipe_shader_from_nir(pipe, b.shader);
}
