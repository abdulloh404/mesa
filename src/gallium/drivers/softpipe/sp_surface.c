/**************************************************************************
 * 
 * Copyright 2007 VMware, Inc.
 * All Rights Reserved.
 * 
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sub license, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 * 
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.
 * IN NO EVENT SHALL VMWARE AND/OR ITS SUPPLIERS BE LIABLE FOR
 * ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 * 
 **************************************************************************/

#include "util/format/u_format.h"
#include "util/u_surface.h"
#include "sp_context.h"
#include "sp_surface.h"
#include "sp_query.h"
#include "sp_tile_cache.h"
#include "util/u_math.h"
#include "util/u_memory.h"
#include "util/u_tile.h"

static bool
sp_blit_is_simple_color_nearest(const struct pipe_blit_info *info)
{
   return info->src.resource->nr_samples <= 1 &&
          info->dst.resource->nr_samples <= 1 &&
          info->filter == PIPE_TEX_FILTER_NEAREST &&
          info->mask == PIPE_MASK_RGBA &&
          !info->sample0_only &&
          !info->dst_sample &&
          !info->scissor_enable &&
          !info->swizzle_enable &&
          !info->window_rectangle_include &&
          info->num_window_rectangles == 0 &&
          !info->alpha_blend &&
          !util_format_is_depth_or_stencil(info->src.format) &&
          !util_format_is_depth_or_stencil(info->dst.format) &&
          !util_format_is_compressed(info->src.format) &&
          !util_format_is_compressed(info->dst.format) &&
          info->src.box.width > 0 &&
          info->src.box.height > 0 &&
          info->src.box.depth > 0 &&
          info->src.box.width == info->dst.box.width &&
          info->src.box.height == info->dst.box.height &&
          info->src.box.depth == info->dst.box.depth;
}

static bool
sp_cpu_blit_color(struct pipe_context *pipe,
                  const struct pipe_blit_info *info)
{
   struct pipe_transfer *src_trans = NULL;
   struct pipe_transfer *dst_trans = NULL;
   void *src_map = NULL;
   void *dst_map = NULL;
   float *rgba;
   bool ok = false;
   const unsigned width = info->src.box.width;
   const unsigned height = info->src.box.height;

   rgba = MALLOC(TILE_SIZE * TILE_SIZE * 4 * sizeof(float));
   if (!rgba)
      return false;

   for (int z = 0; z < info->src.box.depth; z++) {
      const unsigned src_layer = info->src.box.z + z;
      const unsigned dst_layer = info->dst.box.z + z;
      const unsigned src_w = u_minify(info->src.resource->width0,
                                      info->src.level);
      const unsigned src_h = u_minify(info->src.resource->height0,
                                      info->src.level);
      const unsigned dst_w = u_minify(info->dst.resource->width0,
                                      info->dst.level);
      const unsigned dst_h = u_minify(info->dst.resource->height0,
                                      info->dst.level);

      src_map = pipe_texture_map(pipe, info->src.resource, info->src.level,
                                 src_layer, PIPE_MAP_READ, 0, 0,
                                 src_w, src_h, &src_trans);
      if (!src_map)
         goto out;

      dst_map = pipe_texture_map(pipe, info->dst.resource, info->dst.level,
                                 dst_layer, PIPE_MAP_WRITE, 0, 0,
                                 dst_w, dst_h, &dst_trans);
      if (!dst_map)
         goto out;

      for (unsigned y = 0; y < height; y += TILE_SIZE) {
         const unsigned h = MIN2(TILE_SIZE, height - y);
         for (unsigned x = 0; x < width; x += TILE_SIZE) {
            const unsigned w = MIN2(TILE_SIZE, width - x);

            pipe_get_tile_rgba(src_trans, src_map,
                               info->src.box.x + x,
                               info->src.box.y + y,
                               w, h, info->src.format, rgba);
            pipe_put_tile_rgba(dst_trans, dst_map,
                               info->dst.box.x + x,
                               info->dst.box.y + y,
                               w, h, info->dst.format, rgba);
         }
      }

      pipe_texture_unmap(pipe, dst_trans);
      dst_trans = NULL;
      dst_map = NULL;
      pipe_texture_unmap(pipe, src_trans);
      src_trans = NULL;
      src_map = NULL;
   }

   ok = true;

out:
   if (dst_trans)
      pipe_texture_unmap(pipe, dst_trans);
   if (src_trans)
      pipe_texture_unmap(pipe, src_trans);
   FREE(rgba);
   return ok;
}

static void sp_blit(struct pipe_context *pipe,
                    const struct pipe_blit_info *info)
{
   struct softpipe_context *sp = softpipe_context(pipe);

   if (info->render_condition_enable && !softpipe_check_render_cond(sp))
      return;

   if (sp_blit_is_simple_color_nearest(info) &&
       info->src.format == info->dst.format &&
       info->src.resource->format != info->dst.resource->format) {
      util_resource_copy_region(pipe, info->dst.resource, info->dst.level,
                                info->dst.box.x, info->dst.box.y,
                                info->dst.box.z, info->src.resource,
                                info->src.level, &info->src.box);
      return;
   }

   if (sp_blit_is_simple_color_nearest(info) &&
       info->src.resource->format != info->dst.resource->format &&
       sp_cpu_blit_color(pipe, info))
      return;

   if (info->src.resource->nr_samples > 1 &&
       info->dst.resource->nr_samples <= 1 &&
       !util_format_is_depth_or_stencil(info->src.resource->format) &&
       !util_format_is_pure_integer(info->src.resource->format)) {
      debug_printf("softpipe: color resolve unimplemented\n");
      return;
   }

   if (util_try_blit_via_copy_region(pipe, info, sp->render_cond_query != NULL)) {
      return; /* done */
   }

   if (!util_blitter_is_blit_supported(sp->blitter, info)) {
      debug_printf("softpipe: blit unsupported %s -> %s\n",
                   util_format_short_name(info->src.resource->format),
                   util_format_short_name(info->dst.resource->format));
      return;
   }

   /* not sure why this is needed but it is */
   if (softpipe_is_resource_referenced(pipe, info->dst.resource, info->dst.level, info->dst.box.z) == SP_REFERENCED_FOR_WRITE) {
      if (util_format_is_depth_or_stencil(info->dst.resource->format)) {
         sp_flush_tile_cache(sp->zsbuf_cache);
      } else {
         for (int i = 0; i < PIPE_MAX_COLOR_BUFS; i++) {
            if (sp->framebuffer.cbufs[i].texture == info->dst.resource)
               sp_flush_tile_cache(sp->cbuf_cache[i]);
         }
      }
   }

   /* XXX turn off occlusion and streamout queries */

   util_blitter_save_vertex_buffers(sp->blitter, sp->vertex_buffer,
                                    sp->num_vertex_buffers);
   util_blitter_save_vertex_elements(sp->blitter, sp->velems);
   util_blitter_save_vertex_shader(sp->blitter, sp->vs);
   util_blitter_save_geometry_shader(sp->blitter, sp->gs);
   util_blitter_save_so_targets(sp->blitter, sp->num_so_targets,
                     (struct pipe_stream_output_target**)sp->so_targets, MESA_PRIM_UNKNOWN);
   util_blitter_save_rasterizer(sp->blitter, sp->rasterizer);
   util_blitter_save_viewport(sp->blitter, &sp->viewports[0]);
   util_blitter_save_scissor(sp->blitter, &sp->scissors[0]);
   util_blitter_save_fragment_shader(sp->blitter, sp->fs);
   util_blitter_save_blend(sp->blitter, sp->blend);
   util_blitter_save_depth_stencil_alpha(sp->blitter, sp->depth_stencil);
   util_blitter_save_stencil_ref(sp->blitter, &sp->stencil_ref);
   /*util_blitter_save_sample_mask(sp->blitter, sp->sample_mask);*/
   util_blitter_save_framebuffer(sp->blitter, &sp->framebuffer);
   util_blitter_save_fragment_sampler_states(sp->blitter,
                     sp->num_samplers[MESA_SHADER_FRAGMENT],
                     (void**)sp->samplers[MESA_SHADER_FRAGMENT]);
   util_blitter_save_fragment_sampler_views(sp->blitter,
                     sp->num_sampler_views[MESA_SHADER_FRAGMENT],
                     sp->sampler_views[MESA_SHADER_FRAGMENT]);
   util_blitter_save_render_condition(sp->blitter, sp->render_cond_query,
                                      sp->render_cond_cond, sp->render_cond_mode);
   util_blitter_blit(sp->blitter, info, NULL);
}

static void
sp_flush_resource(struct pipe_context *pipe,
                  struct pipe_resource *resource)
{
}

static void
softpipe_clear_render_target(struct pipe_context *pipe,
                             struct pipe_surface *dst,
                             const union pipe_color_union *color,
                             unsigned dstx, unsigned dsty,
                             unsigned width, unsigned height,
                             bool render_condition_enabled)
{
   struct softpipe_context *softpipe = softpipe_context(pipe);

   if (render_condition_enabled && !softpipe_check_render_cond(softpipe))
      return;

   util_clear_render_target(pipe, dst, color,
                            dstx, dsty, width, height);
}


static void
softpipe_clear_depth_stencil(struct pipe_context *pipe,
                             struct pipe_surface *dst,
                             unsigned clear_flags,
                             double depth,
                             unsigned stencil,
                             unsigned dstx, unsigned dsty,
                             unsigned width, unsigned height,
                             bool render_condition_enabled)
{
   struct softpipe_context *softpipe = softpipe_context(pipe);

   if (render_condition_enabled && !softpipe_check_render_cond(softpipe))
      return;

   util_clear_depth_stencil(pipe, dst, clear_flags,
                            depth, stencil,
                            dstx, dsty, width, height);
}


void
sp_init_surface_functions(struct softpipe_context *sp)
{
   sp->pipe.resource_copy_region = util_resource_copy_region;
   sp->pipe.clear_render_target = softpipe_clear_render_target;
   sp->pipe.clear_depth_stencil = softpipe_clear_depth_stencil;
   sp->pipe.blit = sp_blit;
   sp->pipe.flush_resource = sp_flush_resource;
}
