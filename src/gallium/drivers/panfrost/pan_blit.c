/*
 * Copyright (C) 2014 Broadcom
 * Copyright (C) 2019 Collabora, Ltd.
 * Copyright (C) 2026 Arm Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "util/format/u_format.h"
#include "nir/pipe_nir.h"
#include "nir_builder.h"
#include "pan_context.h"
#include "pan_compiler.h"
#include "pan_resource.h"
#include "pan_screen.h"
#include "pan_trace.h"
#include "pan_util.h"

void
panfrost_blitter_save(struct panfrost_context *ctx,
                      const enum panfrost_blitter_op blitter_op)
{
   struct blitter_context *blitter = ctx->blitter;

   util_blitter_save_vertex_buffers(blitter, ctx->vertex_buffers,
                                    util_last_bit(ctx->vb_mask));
   util_blitter_save_vertex_elements(blitter, ctx->vertex);
   util_blitter_save_vertex_shader(blitter,
                                   ctx->uncompiled[MESA_SHADER_VERTEX]);
   util_blitter_save_rasterizer(blitter, ctx->rasterizer);
   util_blitter_save_viewport(blitter, &ctx->pipe_viewport);
   util_blitter_save_so_targets(blitter, 0, NULL, 0);

   if (blitter_op & PAN_SAVE_FRAGMENT_STATE) {
      if (blitter_op & PAN_SAVE_FRAGMENT_CONSTANT)
         util_blitter_save_fragment_constant_buffer_slot(
            blitter, ctx->constant_buffer[MESA_SHADER_FRAGMENT].cb);

      util_blitter_save_blend(blitter, ctx->blend);
      util_blitter_save_depth_stencil_alpha(blitter, ctx->depth_stencil);
      util_blitter_save_stencil_ref(blitter, &ctx->stencil_ref);
      util_blitter_save_fragment_shader(blitter,
                                        ctx->uncompiled[MESA_SHADER_FRAGMENT]);
      util_blitter_save_sample_mask(blitter, ctx->sample_mask,
                                    ctx->min_samples);
      util_blitter_save_scissor(blitter, &ctx->scissor);
   }

   if (blitter_op & PAN_SAVE_FRAMEBUFFER)
      util_blitter_save_framebuffer(blitter, &ctx->pipe_framebuffer);

   if (blitter_op & PAN_SAVE_TEXTURES) {
      util_blitter_save_fragment_sampler_states(
         blitter, ctx->sampler_count[MESA_SHADER_FRAGMENT],
         (void **)(&ctx->samplers[MESA_SHADER_FRAGMENT]));
      util_blitter_save_fragment_sampler_views(
         blitter, ctx->sampler_view_count[MESA_SHADER_FRAGMENT],
         (struct pipe_sampler_view **)&ctx->sampler_views[MESA_SHADER_FRAGMENT]);
   }

   if (!(blitter_op & PAN_DISABLE_RENDER_COND)) {
      util_blitter_save_render_condition(blitter,
                                         (struct pipe_query *)ctx->cond_query,
                                         ctx->cond_cond, ctx->cond_mode);
   }
}

void
panfrost_blit_no_afbc_legalization(struct pipe_context *pipe,
                                   const struct pipe_blit_info *info)
{
   PAN_TRACE_FUNC(PAN_TRACE_GL_BLIT);

   struct panfrost_context *ctx = pan_context(pipe);

   panfrost_blitter_save(ctx, info->render_condition_enable
                                 ? PAN_RENDER_BLIT_COND
                                 : PAN_RENDER_BLIT);
   util_blitter_blit(ctx->blitter, info, NULL);
}

static bool
panfrost_staging_blit_supported(const struct pipe_blit_info *info)
{
   switch (info->src.resource->target) {
   case PIPE_TEXTURE_2D:
   case PIPE_TEXTURE_2D_ARRAY:
   case PIPE_TEXTURE_3D:
      break;
   default:
      return false;
   }

   if (info->mask & ~PIPE_MASK_RGBA)
      return false;

   if (info->src.format != info->dst.format)
      return false;

   if (info->filter != PIPE_TEX_FILTER_NEAREST)
      return false;

   if (info->src.resource->nr_samples > 1 ||
       info->dst.resource->nr_samples > 1)
      return false;

   if (info->sample0_only || info->dst_sample)
      return false;

   if (info->swizzle_enable || info->alpha_blend)
      return false;

   if (info->src.box.width != info->dst.box.width ||
       info->src.box.height != info->dst.box.height ||
       info->src.box.depth != info->dst.box.depth)
      return false;

   if (info->src.box.width < 0 || info->src.box.height < 0 ||
       info->src.box.depth < 0)
      return false;

   return true;
}

static void *
panfrost_create_staging_blit_fs(struct pipe_context *pipe,
                                enum pipe_texture_target target)
{
   enum glsl_sampler_dim dim;
   bool is_array;
   unsigned coord_components;

   switch (target) {
   case PIPE_TEXTURE_2D:
      dim = GLSL_SAMPLER_DIM_2D;
      is_array = false;
      coord_components = 2;
      break;
   case PIPE_TEXTURE_2D_ARRAY:
      dim = GLSL_SAMPLER_DIM_2D;
      is_array = true;
      coord_components = 3;
      break;
   case PIPE_TEXTURE_3D:
      dim = GLSL_SAMPLER_DIM_3D;
      is_array = false;
      coord_components = 3;
      break;
   default:
      return NULL;
   }

   struct panfrost_context *ctx = pan_context(pipe);
   struct panfrost_device *dev = pan_device(pipe->screen);
   const nir_shader_compiler_options *compiler_options =
      pan_get_nir_shader_compiler_options(dev->arch, false);
   nir_builder b = nir_builder_init_simple_shader(
      MESA_SHADER_FRAGMENT, compiler_options, "panfrost_staging_blit");
   b.shader->info.num_ubos = ctx->blitter->cb_slot + 1;
   b.shader->info.first_ubo_is_default_ubo = true;

   nir_def *offset = nir_load_ubo(
      &b, 4, 32, nir_imm_int(&b, ctx->blitter->cb_slot), nir_imm_int(&b, 0),
      .align_mul = 4, .align_offset = 0, .range_base = 0, .range = 16);

   nir_def *xy = nir_fadd(&b, nir_channels(&b, nir_load_frag_coord(&b), 0x3),
                          nir_channels(&b, offset, 0x3));
   nir_def *xyi = nir_f2i32(&b, xy);
   nir_def *coord = xyi;

   if (coord_components == 3) {
      nir_def *barycentric = nir_load_barycentric_pixel(
         &b, 32, .interp_mode = INTERP_MODE_NOPERSPECTIVE);
      nir_def *texcoord = nir_load_interpolated_input(
         &b, 4, 32, barycentric, nir_imm_int(&b, 0),
         .dest_type = nir_type_float32,
         .io_semantics.location = VARYING_SLOT_VAR0,
         .io_semantics.num_slots = 1);
      nir_def *z = nir_f2i32(&b, nir_channel(&b, texcoord, 2));

      coord = nir_vec3(&b, nir_channel(&b, xyi, 0),
                       nir_channel(&b, xyi, 1), z);
   }

   nir_def *texel = nir_txf(&b, coord, .lod = nir_imm_int(&b, 0),
                            .texture_index = 0, .sampler_index = 0, .dim = dim,
                            .is_array = is_array,
                            .dest_type = nir_type_float32);
   nir_store_output(&b, texel, nir_imm_int(&b, 0), .src_type = nir_type_float32,
                    .io_semantics.location = FRAG_RESULT_DATA0,
                    .io_semantics.num_slots = 1,
                    .write_mask = nir_component_mask(texel->num_components));

   nir_shader_gather_info(b.shader, nir_shader_get_entrypoint(b.shader));

   b.shader->info.num_textures = 1;
   BITSET_SET(b.shader->info.textures_used, 0);
   BITSET_SET(b.shader->info.textures_used_by_txf, 0);
   BITSET_SET(b.shader->info.samplers_used, 0);

   return pipe_shader_from_nir(pipe, b.shader);
}

bool
panfrost_staging_blit(struct pipe_context *pipe,
                      const struct pipe_blit_info *info)
{
   struct panfrost_context *ctx = pan_context(pipe);

   if (!panfrost_staging_blit_supported(info))
      return false;

   void **fs = &ctx->staging_blit_fs[info->src.resource->target];
   if (!*fs)
      *fs = panfrost_create_staging_blit_fs(pipe, info->src.resource->target);

   if (!*fs)
      return false;

   const float offset[4] = {
      info->src.box.x - info->dst.box.x,
      info->src.box.y - info->dst.box.y,
      info->src.box.z - info->dst.box.z,
      0.0f,
   };
   const struct pipe_constant_buffer cb = {
      .user_buffer = offset,
      .buffer_size = sizeof(offset),
   };

   panfrost_blitter_save(ctx, (info->render_condition_enable
                                  ? PAN_RENDER_BLIT_COND
                                  : PAN_RENDER_BLIT) |
                                 PAN_SAVE_FRAGMENT_CONSTANT);
   pipe->set_constant_buffer(pipe, MESA_SHADER_FRAGMENT,
                             ctx->blitter->cb_slot, &cb);
   util_blitter_blit(ctx->blitter, info, *fs);
   util_blitter_restore_constant_buffer_state(ctx->blitter);

   return true;
}

void
panfrost_blit(struct pipe_context *pipe, const struct pipe_blit_info *info)
{
   PAN_TRACE_FUNC(PAN_TRACE_GL_BLIT);

   struct panfrost_context *ctx = pan_context(pipe);

   if (info->render_condition_enable && !panfrost_render_condition_check(ctx))
      return;

   if (!util_blitter_is_blit_supported(ctx->blitter, info))
      UNREACHABLE("Unsupported blit\n");

   /* Legalize here because it could trigger a recursive blit otherwise */
   struct panfrost_resource *src = pan_resource(info->src.resource);
   enum pipe_format src_view_format = util_format_linear(info->src.format);
   pan_legalize_format(ctx, src, src_view_format, false, false);

   struct panfrost_resource *dst = pan_resource(info->dst.resource);
   enum pipe_format dst_view_format = util_format_linear(info->dst.format);
   pan_legalize_format(ctx, dst, dst_view_format, true, false);

   panfrost_flush_all_batches(ctx, "Blit");
   panfrost_blit_no_afbc_legalization(pipe, info);
   panfrost_flush_all_batches(ctx, "Blit");
}
