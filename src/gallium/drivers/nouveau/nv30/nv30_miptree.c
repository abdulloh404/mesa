/*
 * Copyright 2012 Red Hat Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
 * OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
 * ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
 * OTHER DEALINGS IN THE SOFTWARE.
 *
 * Authors: Ben Skeggs
 *
 */

#include "util/format/u_format.h"
#include "util/u_inlines.h"
#include "util/u_surface.h"

#include "nv_m2mf.xml.h"
#include "nv_object.xml.h"
#include "nv30/nv30_screen.h"
#include "nv30/nv30_context.h"
#include "nv30/nv30_resource.h"
#include "nv30/nv30_transfer.h"
#include "nv30/nv30_winsys.h"

static inline unsigned
layer_offset(struct pipe_resource *pt, unsigned level, unsigned layer)
{
   struct nv30_miptree *mt = nv30_miptree(pt);
   struct nv30_miptree_level *lvl = &mt->level[level];

   if (pt->target == PIPE_TEXTURE_CUBE)
      return (layer * mt->layer_size) + lvl->offset;

   return lvl->offset + (layer * lvl->zslice_size);
}

bool
nv30_miptree_get_handle(struct pipe_screen *pscreen,
                        struct pipe_context *context,
                        struct pipe_resource *pt,
                        struct winsys_handle *handle,
                        unsigned usage)
{
   if (pt->target == PIPE_BUFFER)
      return false;

   struct nv30_miptree *mt = nv30_miptree(pt);
   unsigned stride;

   if (!mt || !mt->base.bo)
      return false;

   stride = mt->level[0].pitch;

   return nouveau_screen_bo_get_handle(pscreen, mt->base.bo, stride, handle);
}

void
nv30_miptree_destroy(struct pipe_screen *pscreen, struct pipe_resource *pt)
{
   struct nv30_miptree *mt = nv30_miptree(pt);

   nouveau_bo_ref(NULL, &mt->base.bo);
   FREE(mt);
}

struct nv30_transfer {
   struct pipe_transfer base;
   struct nv30_rect img;
   struct nv30_rect tmp;
   unsigned nblocksx;
   unsigned nblocksy;
};

static inline struct nv30_transfer *
nv30_transfer(struct pipe_transfer *ptx)
{
   return (struct nv30_transfer *)ptx;
}

static inline void
define_rect(struct pipe_resource *pt, unsigned level, unsigned z,
            unsigned x, unsigned y, unsigned w, unsigned h,
            struct nv30_rect *rect)
{
   struct nv30_miptree *mt = nv30_miptree(pt);
   struct nv30_miptree_level *lvl = &mt->level[level];

   rect->w = u_minify(pt->width0, level) << mt->ms_x;
   rect->w = util_format_get_nblocksx(pt->format, rect->w);
   rect->h = u_minify(pt->height0, level) << mt->ms_y;
   rect->h = util_format_get_nblocksy(pt->format, rect->h);
   rect->d = 1;
   rect->z = 0;
   if (mt->swizzled) {
      if (pt->target == PIPE_TEXTURE_3D) {
         rect->d = u_minify(pt->depth0, level);
         rect->z = z; z = 0;
      }
      rect->pitch = 0;
   } else {
      rect->pitch = lvl->pitch;
   }

   rect->bo     = mt->base.bo;
   rect->domain = NOUVEAU_BO_VRAM;
   rect->offset = layer_offset(pt, level, z);
   rect->cpp    = util_format_get_blocksize(pt->format);

   rect->x0     = util_format_get_nblocksx(pt->format, x) << mt->ms_x;
   rect->y0     = util_format_get_nblocksy(pt->format, y) << mt->ms_y;
   rect->x1     = rect->x0 + (util_format_get_nblocksx(pt->format, w) << mt->ms_x);
   rect->y1     = rect->y0 + (util_format_get_nblocksy(pt->format, h) << mt->ms_y);

   /* XXX There's some indication that swizzled formats > 4 bytes are treated
    * differently. However that only applies to RGBA16_FLOAT, RGBA32_FLOAT,
    * and the DXT* formats. The former aren't properly supported yet, and the
    * latter avoid swizzled layouts.

   if (mt->swizzled && rect->cpp > 4) {
      unsigned scale = rect->cpp / 4;
      rect->w *= scale;
      rect->x0 *= scale;
      rect->x1 *= scale;
      rect->cpp = 4;
   }
   */
}

void
nv30_resource_copy_region(struct pipe_context *pipe,
                          struct pipe_resource *dstres, unsigned dst_level,
                          unsigned dstx, unsigned dsty, unsigned dstz,
                          struct pipe_resource *srcres, unsigned src_level,
                          const struct pipe_box *src_box)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   struct nv30_rect src, dst;

   if (dstres->target == PIPE_BUFFER && srcres->target == PIPE_BUFFER) {
      nouveau_copy_buffer(&nv30->base,
                          nv04_resource(dstres), dstx,
                          nv04_resource(srcres), src_box->x, src_box->width);
      return;
   }

   nv30_shadow_access(nv30, srcres, false);
   nv30_shadow_access(nv30, dstres, true);

   define_rect(srcres, src_level, src_box->z, src_box->x, src_box->y,
                       src_box->width, src_box->height, &src);
   define_rect(dstres, dst_level, dstz, dstx, dsty,
                       src_box->width, src_box->height, &dst);

   nv30_transfer_rect(nv30, NEAREST, &src, &dst);
}

static void
nv30_resource_resolve(struct nv30_context *nv30,
                      const struct pipe_blit_info *info)
{
   struct nv30_miptree *src_mt = nv30_miptree(info->src.resource);
   struct nv30_rect src, dst;
   unsigned x, x0, x1, y, y1, w, h;

   define_rect(info->src.resource, 0, info->src.box.z, info->src.box.x,
      info->src.box.y, info->src.box.width, info->src.box.height, &src);
   define_rect(info->dst.resource, 0, info->dst.box.z, info->dst.box.x,
      info->dst.box.y, info->dst.box.width, info->dst.box.height, &dst);

   x0 = src.x0;
   x1 = src.x1;
   y1 = src.y1;

   /* On nv3x we must use sifm which is restricted to 1024x1024 tiles */
   for (y = src.y0; y < y1; y += h) {
      h = y1 - y;
      if (h > 1024)
         h = 1024;

      src.y0 = 0;
      src.y1 = h;
      src.h = h;

      dst.y1 = dst.y0 + (h >> src_mt->ms_y);
      dst.h = h >> src_mt->ms_y;

      for (x = x0; x < x1; x += w) {
         w = x1 - x;
         if (w > 1024)
            w = 1024;

         src.offset = y * src.pitch + x * src.cpp;
         src.x0 = 0;
         src.x1 = w;
         src.w = w;

         dst.offset = (y >> src_mt->ms_y) * dst.pitch +
                      (x >> src_mt->ms_x) * dst.cpp;
         dst.x1 = dst.x0 + (w >> src_mt->ms_x);
         dst.w = w >> src_mt->ms_x;

         nv30_transfer_rect(nv30, BILINEAR, &src, &dst);
      }
   }
}

static void
nv30_blitter_save(struct nv30_context *nv30)
{
   /* XXX turn off occlusion queries */

   util_blitter_save_vertex_buffers(nv30->blitter, nv30->vtxbuf, nv30->num_vtxbufs);
   util_blitter_save_vertex_elements(nv30->blitter, nv30->vertex);
   util_blitter_save_vertex_shader(nv30->blitter, nv30->vertprog.program);
   util_blitter_save_rasterizer(nv30->blitter, nv30->rast);
   util_blitter_save_viewport(nv30->blitter, &nv30->viewport);
   util_blitter_save_scissor(nv30->blitter, &nv30->scissor);
   util_blitter_save_fragment_shader(nv30->blitter, nv30->fragprog.program);
   util_blitter_save_blend(nv30->blitter, nv30->blend);
   util_blitter_save_depth_stencil_alpha(nv30->blitter,
                                         nv30->zsa);
   util_blitter_save_stencil_ref(nv30->blitter, &nv30->stencil_ref);
   util_blitter_save_sample_mask(nv30->blitter, nv30->sample_mask, 0);
   util_blitter_save_framebuffer(nv30->blitter, &nv30->framebuffer);
   util_blitter_save_fragment_sampler_states(nv30->blitter,
                     nv30->fragprog.num_samplers,
                     (void**)nv30->fragprog.samplers);
   util_blitter_save_fragment_sampler_views(nv30->blitter,
                     nv30->fragprog.num_textures, nv30->fragprog.textures);
   util_blitter_save_render_condition(nv30->blitter, nv30->render_cond_query,
                                      nv30->render_cond_cond, nv30->render_cond_mode);
}

/* Copy between the real zeta surface and the temporary one, in the
 * direction given by load.
 */
static void
nv30_zshadow_copy(struct nv30_context *nv30, bool load)
{
   struct pipe_surface *real = &nv30->zshadow.real;
   struct pipe_resource *res = nv30->zshadow.res;
   unsigned w = MIN2(res->width0, u_minify(real->texture->width0, real->level));
   unsigned h = MIN2(res->height0, u_minify(real->texture->height0, real->level));

   if (res->format == real->format) {
      struct nv30_rect rr, sr;

      define_rect(real->texture, real->level, real->first_layer, 0, 0, w, h,
                  &rr);
      define_rect(res, 0, 0, 0, 0, w, h, &sr);
      if (load)
         nv30_transfer_rect(nv30, NEAREST, &rr, &sr);
      else
         nv30_transfer_rect(nv30, NEAREST, &sr, &rr);
   } else {
      struct pipe_blit_info info;
      struct pipe_box rbox, sbox;

      u_box_2d_zslice(0, 0, real->first_layer, w, h, &rbox);
      u_box_2d(0, 0, w, h, &sbox);

      memset(&info, 0, sizeof(info));
      info.src.resource = load ? real->texture : res;
      info.src.level = load ? real->level : 0;
      info.src.format = load ? real->format : res->format;
      info.src.box = load ? rbox : sbox;
      info.dst.resource = load ? res : real->texture;
      info.dst.level = load ? 0 : real->level;
      info.dst.format = load ? res->format : real->format;
      info.dst.box = load ? sbox : rbox;
      /* One of the two formats is Z16, so there is no stencil to copy.
       * The real stencil is left alone, see no_stencil.
       */
      info.mask = PIPE_MASK_Z;
      info.filter = PIPE_TEX_FILTER_NEAREST;

      if (!util_blitter_is_blit_supported(nv30->blitter, &info)) {
         debug_printf("nv30: cannot copy %s zeta to %s\n",
                      util_format_short_name(info.src.format),
                      util_format_short_name(info.dst.format));
         return;
      }
      nv30_blitter_save(nv30);
      util_blitter_blit(nv30->blitter, &info, NULL);
   }
}

void
nv30_zshadow_release(struct nv30_context *nv30)
{
   if (!nv30->zshadow.res)
      return;

   /* Copying with the blitter rebinds the framebuffer, which comes back
    * here, so clear dirty first.
    */
   if (nv30->zshadow.dirty) {
      nv30->zshadow.dirty = false;
      nv30_zshadow_copy(nv30, false);
   }

   pipe_resource_reference(&nv30->zshadow.res, NULL);
   pipe_resource_reference(&nv30->zshadow.real.texture, NULL);
   memset(&nv30->zshadow, 0, sizeof(nv30->zshadow));
}

/* Pick the zeta surface the hardware renders to for fb, creating or
 * releasing the temporary zeta as needed. Returns false if the zeta has
 * to be left out entirely.
 */
bool
nv30_zshadow_update(struct nv30_context *nv30,
                    const struct pipe_framebuffer_state *fb,
                    struct pipe_surface *hw_zsbuf)
{
   struct pipe_resource tmpl, *res = nv30->zshadow.res;
   bool need = false, drop = false, same;

   *hw_zsbuf = fb->zsbuf;

   if (fb->nr_cbufs && fb->cbufs[0].texture && fb->zsbuf.texture) {
      const struct pipe_surface *cbuf = &fb->cbufs[0];
      struct pipe_resource *cres = cbuf->texture;
      struct pipe_resource *zres = fb->zsbuf.texture;
      bool cswz = nv30_miptree(cres)->swizzled;
      bool c32 = util_format_get_blocksize(cbuf->format) > 2;
      bool z32 = util_format_get_blocksize(fb->zsbuf.format) > 2;

      if (cswz == nv30_miptree(zres)->swizzled && (!cswz || c32 == z32)) {
         /* fine as is */
      } else if (cres->nr_samples > 1 || zres->nr_samples > 1) {
         /* Multisampled surfaces are always linear, so this is a single
          * sampled swizzled surface paired with a multisampled one.
          */
         drop = true;
      } else {
         need = true;
         memset(&tmpl, 0, sizeof(tmpl));
         tmpl.target = cswz ? PIPE_TEXTURE_2D : PIPE_TEXTURE_RECT;
         tmpl.format = fb->zsbuf.format;
         if (cswz && c32 != z32)
            tmpl.format = c32 ? PIPE_FORMAT_X8Z24_UNORM : PIPE_FORMAT_Z16_UNORM;
         tmpl.width0 = u_minify(cres->width0, cbuf->level);
         tmpl.height0 = u_minify(cres->height0, cbuf->level);
         tmpl.depth0 = 1;
         tmpl.array_size = 1;
         tmpl.bind = PIPE_BIND_DEPTH_STENCIL | PIPE_BIND_SAMPLER_VIEW;
      }
   }

   same = need && res && pipe_surface_equal(&fb->zsbuf, &nv30->zshadow.real) &&
          res->format == tmpl.format && res->target == tmpl.target &&
          res->width0 == tmpl.width0 && res->height0 == tmpl.height0;

   if (!same) {
      if (nv30->blitter->running) {
         /* The blitter's own framebuffers never need a temporary zeta, and
          * the blitter restores the previous framebuffer when it is done,
          * so keep the temporary zeta around for that.
          */
         nv30->zshadow.active = false;
         if (need || drop)
            goto drop;
         return true;
      }

      nv30_zshadow_release(nv30);
      if (drop)
         goto drop;
      if (!need)
         return true;

      res = nv30->base.pipe.screen->resource_create(nv30->base.pipe.screen,
                                                    &tmpl);
      if (!res)
         goto drop;
      nv30->zshadow.res = res;
      nv30->zshadow.real = fb->zsbuf;
      nv30->zshadow.real.texture = NULL;
      pipe_resource_reference(&nv30->zshadow.real.texture, fb->zsbuf.texture);
   }

   nv30->zshadow.active = true;
   memset(hw_zsbuf, 0, sizeof(*hw_zsbuf));
   hw_zsbuf->texture = res;
   hw_zsbuf->format = res->format;
   return true;

drop:
   debug_printf("nv30: mismatched color and zeta, ignoring zeta\n");
   nv30->zshadow.active = false;
   memset(hw_zsbuf, 0, sizeof(*hw_zsbuf));
   return false;
}

/* Called before rendering to the framebuffer, cleared says whether the
 * rendering replaces all of the temporary zeta's contents.
 */
void
nv30_zshadow_prepare(struct nv30_context *nv30, bool cleared)
{
   if (!nv30->zshadow.active || nv30->blitter->running)
      return;

   if (!nv30->zshadow.valid && !cleared)
      nv30_zshadow_copy(nv30, true);
   nv30->zshadow.valid = true;
   nv30->zshadow.dirty = true;
}

/* The 32bpp format a 16bpp color buffer is rendered as, see
 * nv30_cshadow_update(), or PIPE_FORMAT_NONE if there is none.
 */
static enum pipe_format
nv30_cshadow_format(enum pipe_format format)
{
   const struct util_format_description *desc = util_format_description(format);

   if (util_format_get_blocksize(format) != 2 ||
       desc->colorspace != UTIL_FORMAT_COLORSPACE_RGB ||
       !util_format_is_unorm(format))
      return PIPE_FORMAT_NONE;

   /* The packed formats, which on big endian hosts aren't B8G8R8A8. */
   return util_format_has_alpha(format) ? PIPE_FORMAT_BGRA8888_UNORM :
                                          PIPE_FORMAT_BGRX8888_UNORM;
}

/* Copy between the real color surface and the temporary one, in the
 * direction given by load.
 */
static void
nv30_cshadow_copy(struct nv30_context *nv30, bool load)
{
   struct pipe_surface *real = &nv30->cshadow.real;
   struct pipe_resource *res = nv30->cshadow.res;
   unsigned w = res->width0, h = res->height0;
   struct pipe_blit_info info;
   struct pipe_box rbox, sbox;

   u_box_2d_zslice(0, 0, real->first_layer, w, h, &rbox);
   u_box_2d(0, 0, w, h, &sbox);

   memset(&info, 0, sizeof(info));
   info.src.resource = load ? real->texture : res;
   info.src.level = load ? real->level : 0;
   info.src.format = load ? real->format : res->format;
   info.src.box = load ? rbox : sbox;
   info.dst.resource = load ? res : real->texture;
   info.dst.level = load ? 0 : real->level;
   info.dst.format = load ? res->format : real->format;
   info.dst.box = load ? sbox : rbox;
   info.mask = PIPE_MASK_RGBA;
   info.filter = PIPE_TEX_FILTER_NEAREST;

   nv30_blitter_save(nv30);
   util_blitter_blit(nv30->blitter, &info, NULL);
}

void
nv30_cshadow_release(struct nv30_context *nv30)
{
   if (!nv30->cshadow.res)
      return;

   /* Copying with the blitter rebinds the framebuffer, which comes back
    * here, so clear dirty first.
    */
   if (nv30->cshadow.dirty) {
      nv30->cshadow.dirty = false;
      nv30_cshadow_copy(nv30, false);
   }

   pipe_resource_reference(&nv30->cshadow.res, NULL);
   pipe_resource_reference(&nv30->cshadow.real.texture, NULL);
   memset(&nv30->cshadow, 0, sizeof(nv30->cshadow));
}

/* Pick the surface the hardware renders color buffer 0 of fb to. A
 * swizzled 16bpp color buffer can only be paired with a Z16 zeta, so if
 * the zeta has stencil, render to a 32bpp temporary color buffer instead
 * and keep the real zeta. Without this, nv30_zshadow_update() would pick
 * a Z16 temporary zeta and stencil would be lost.
 */
void
nv30_cshadow_update(struct nv30_context *nv30,
                    const struct pipe_framebuffer_state *fb,
                    struct pipe_surface *hw_cbuf)
{
   struct pipe_resource tmpl, *res = nv30->cshadow.res;
   bool need = false, same;

   if (fb->nr_cbufs == 1 && fb->cbufs[0].texture && fb->zsbuf.texture) {
      const struct pipe_surface *cbuf = &fb->cbufs[0];
      struct pipe_resource *cres = cbuf->texture;
      struct pipe_resource *zres = fb->zsbuf.texture;
      enum pipe_format format = nv30_cshadow_format(cbuf->format);

      if (cres->nr_samples <= 1 &&
          nv30_miptree(cres)->swizzled && nv30_miptree(zres)->swizzled &&
          util_format_get_blocksize(fb->zsbuf.format) == 4 &&
          util_format_has_stencil(util_format_description(fb->zsbuf.format)) &&
          format != PIPE_FORMAT_NONE) {
         need = true;
         memset(&tmpl, 0, sizeof(tmpl));
         tmpl.target = PIPE_TEXTURE_2D;
         tmpl.format = format;
         tmpl.width0 = u_minify(cres->width0, cbuf->level);
         tmpl.height0 = u_minify(cres->height0, cbuf->level);
         tmpl.depth0 = 1;
         tmpl.array_size = 1;
         tmpl.bind = PIPE_BIND_RENDER_TARGET | PIPE_BIND_SAMPLER_VIEW;
      }
   }

   same = need && res && pipe_surface_equal(&fb->cbufs[0], &nv30->cshadow.real) &&
          res->format == tmpl.format &&
          res->width0 == tmpl.width0 && res->height0 == tmpl.height0;

   if (!same) {
      if (nv30->blitter->running) {
         /* As for the temporary zeta, keep it around for the framebuffer
          * the blitter restores when it is done. The blitter's own
          * framebuffers have no zeta, so they never need one.
          */
         nv30->cshadow.active = false;
         return;
      }

      nv30_cshadow_release(nv30);
      if (!need)
         return;

      res = nv30->base.pipe.screen->resource_create(nv30->base.pipe.screen,
                                                    &tmpl);
      if (!res)
         return;
      nv30->cshadow.res = res;
      nv30->cshadow.real = fb->cbufs[0];
      nv30->cshadow.real.texture = NULL;
      pipe_resource_reference(&nv30->cshadow.real.texture, fb->cbufs[0].texture);
   }

   nv30->cshadow.active = true;
   memset(hw_cbuf, 0, sizeof(*hw_cbuf));
   hw_cbuf->texture = res;
   hw_cbuf->format = res->format;
}

/* Called before rendering to the framebuffer, cleared says whether the
 * rendering replaces all of the temporary color buffer's contents.
 */
void
nv30_cshadow_prepare(struct nv30_context *nv30, bool cleared)
{
   if (!nv30->cshadow.active || nv30->blitter->running)
      return;

   if (!nv30->cshadow.valid && !cleared)
      nv30_cshadow_copy(nv30, true);
   nv30->cshadow.valid = true;
   nv30->cshadow.dirty = true;
}

/* Called before res is accessed other than by rendering to the framebuffer,
 * write says whether the access may change its contents.
 */
void
nv30_shadow_access(struct nv30_context *nv30, struct pipe_resource *res,
                   bool write)
{
   if (!res || nv30->blitter->running)
      return;

   if (res == nv30->zshadow.real.texture) {
      if (nv30->zshadow.dirty) {
         nv30->zshadow.dirty = false;
         nv30_zshadow_copy(nv30, false);
      }
      if (write)
         nv30->zshadow.valid = false;
   }

   if (res == nv30->cshadow.real.texture) {
      if (nv30->cshadow.dirty) {
         nv30->cshadow.dirty = false;
         nv30_cshadow_copy(nv30, false);
      }
      if (write)
         nv30->cshadow.valid = false;
   }
}

/* Called before a draw: the bound textures may include the real color
 * buffer or zeta.
 */
void
nv30_shadow_sample(struct nv30_context *nv30)
{
   if (!nv30->zshadow.dirty && !nv30->cshadow.dirty)
      return;

   for (unsigned i = 0; i < nv30->fragprog.num_textures; i++) {
      if (nv30->fragprog.textures[i])
         nv30_shadow_access(nv30, nv30->fragprog.textures[i]->texture, false);
   }
   for (unsigned i = 0; i < nv30->vertprog.num_textures; i++) {
      if (nv30->vertprog.textures[i])
         nv30_shadow_access(nv30, nv30->vertprog.textures[i]->texture, false);
   }
}

/* The hardware can't render to a swizzled surface one pixel wide, it
 * addresses the rows in pairs, and it rounds the render target offset down
 * to 64 bytes, which the small mipmap levels aren't aligned to. Blit those
 * to a linear temporary instead and copy that into place. The copy can't
 * scissor, blend or honor a render condition, so leave such blits to the
 * blitter.
 */
static bool
nv30_blit_via_linear(struct nv30_context *nv30, const struct pipe_blit_info *info)
{
   struct pipe_resource *dst = info->dst.resource;
   struct pipe_screen *pscreen = nv30->base.pipe.screen;
   const struct pipe_box *box = &info->dst.box;
   struct pipe_resource tmpl, *tmp;
   struct pipe_blit_info tinfo = *info;
   struct nv30_rect sr, dr;
   unsigned w = u_minify(dst->width0, info->dst.level);
   unsigned h = u_minify(dst->height0, info->dst.level);

   if (!nv30_miptree(dst)->swizzled || dst->target == PIPE_TEXTURE_3D ||
       util_format_is_depth_or_stencil(dst->format) ||
       info->scissor_enable || info->alpha_blend ||
       (info->render_condition_enable && nv30->render_cond_query) ||
       box->width <= 0 || box->height <= 0 || box->depth != 1)
      return false;
   if (w > 1 && !(layer_offset(dst, info->dst.level, box->z) & 63))
      return false;

   memset(&tmpl, 0, sizeof(tmpl));
   tmpl.target = PIPE_TEXTURE_RECT;
   tmpl.format = dst->format;
   tmpl.width0 = w;
   tmpl.height0 = h;
   tmpl.depth0 = 1;
   tmpl.array_size = 1;
   tmpl.bind = PIPE_BIND_RENDER_TARGET;
   tmp = pscreen->resource_create(pscreen, &tmpl);
   if (!tmp)
      return false;

   tinfo.dst.resource = tmp;
   tinfo.dst.level = 0;
   tinfo.dst.box.z = 0;
   nv30_blitter_save(nv30);
   util_blitter_blit(nv30->blitter, &tinfo, NULL);

   define_rect(tmp, 0, 0, box->x, box->y, box->width, box->height, &sr);
   define_rect(dst, info->dst.level, box->z, box->x, box->y,
               box->width, box->height, &dr);
   nv30_transfer_rect(nv30, NEAREST, &sr, &dr);

   pipe_resource_reference(&tmp, NULL);
   return true;
}

void
nv30_blit(struct pipe_context *pipe,
          const struct pipe_blit_info *blit_info)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   struct pipe_blit_info info = *blit_info;

   nv30_shadow_access(nv30, info.src.resource, false);
   nv30_shadow_access(nv30, info.dst.resource, true);

   if (info.src.resource->nr_samples > 1 &&
       info.dst.resource->nr_samples <= 1 &&
       !util_format_is_depth_or_stencil(info.src.resource->format) &&
       !util_format_is_pure_integer(info.src.resource->format)) {
      nv30_resource_resolve(nv30, blit_info);
      return;
   }

   if (util_try_blit_via_copy_region(pipe, &info, nv30->render_cond_query != NULL)) {
      return; /* done */
   }

   /* Stencil sits in the low byte of a Z24S8 texel, which is the blue
    * channel of the same texel seen as packed BGRA8888, so blit it as
    * color with only blue written.
    */
   if ((info.mask & PIPE_MASK_S) &&
       info.src.format == PIPE_FORMAT_S8_UINT_Z24_UNORM &&
       info.dst.format == PIPE_FORMAT_S8_UINT_Z24_UNORM) {
      struct pipe_blit_info sinfo = info;

      sinfo.src.format = PIPE_FORMAT_BGRA8888_UNORM;
      sinfo.dst.format = PIPE_FORMAT_BGRA8888_UNORM;
      sinfo.mask = PIPE_MASK_B;
      sinfo.filter = PIPE_TEX_FILTER_NEAREST;

      if (util_blitter_is_blit_supported(nv30->blitter, &sinfo)) {
         nv30_blitter_save(nv30);
         util_blitter_blit(nv30->blitter, &sinfo, NULL);
         info.mask &= ~PIPE_MASK_S;
      }
   }

   if (info.mask & PIPE_MASK_S) {
      debug_printf("nv30: cannot blit stencil, skipping\n");
      info.mask &= ~PIPE_MASK_S;
   }

   if (!info.mask)
      return;

   if (!util_blitter_is_blit_supported(nv30->blitter, &info)) {
      debug_printf("nv30: blit unsupported %s -> %s\n",
                   util_format_short_name(info.src.resource->format),
                   util_format_short_name(info.dst.resource->format));
      return;
   }

   if (nv30_blit_via_linear(nv30, &info))
      return;

   nv30_blitter_save(nv30);
   util_blitter_blit(nv30->blitter, &info, NULL);
}

void
nv30_flush_resource(struct pipe_context *pipe,
                    struct pipe_resource *resource)
{
   nv30_shadow_access(nv30_context(pipe), resource, false);
}

void *
nv30_miptree_transfer_map(struct pipe_context *pipe, struct pipe_resource *pt,
                          unsigned level, unsigned usage,
                          const struct pipe_box *box,
                          struct pipe_transfer **ptransfer)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   struct nouveau_device *dev = nv30->screen->base.device;
   struct nv30_miptree *mt = nv30_miptree(pt);
   struct nv30_transfer *tx;
   unsigned access = 0;
   int ret;

   nv30_shadow_access(nv30, pt, usage & PIPE_MAP_WRITE);

   tx = CALLOC_STRUCT(nv30_transfer);
   if (!tx)
      return NULL;
   pipe_resource_reference(&tx->base.resource, pt);
   tx->base.level = level;
   tx->base.usage = usage;
   tx->base.box = *box;
   tx->base.stride = align(util_format_get_nblocksx(pt->format, box->width) *
                           util_format_get_blocksize(pt->format), 64);
   tx->base.layer_stride = util_format_get_nblocksy(pt->format, box->height) *
                           tx->base.stride;

   tx->nblocksx = util_format_get_nblocksx(pt->format, box->width);
   tx->nblocksy = util_format_get_nblocksy(pt->format, box->height);

   define_rect(pt, level, box->z, box->x, box->y,
               box->width, box->height, &tx->img);

   ret = nouveau_bo_new(dev, NOUVEAU_BO_GART | NOUVEAU_BO_MAP, 0,
                        tx->base.layer_stride * tx->base.box.depth, NULL,
                        &tx->tmp.bo);
   if (ret) {
      pipe_resource_reference(&tx->base.resource, NULL);
      FREE(tx);
      return NULL;
   }

   tx->tmp.domain = NOUVEAU_BO_GART;
   tx->tmp.offset = 0;
   tx->tmp.pitch  = tx->base.stride;
   tx->tmp.cpp    = tx->img.cpp;
   tx->tmp.w      = tx->nblocksx;
   tx->tmp.h      = tx->nblocksy;
   tx->tmp.d      = 1;
   tx->tmp.x0     = 0;
   tx->tmp.y0     = 0;
   tx->tmp.x1     = tx->tmp.w;
   tx->tmp.y1     = tx->tmp.h;
   tx->tmp.z      = 0;

   if (usage & PIPE_MAP_READ) {
      bool is_3d = mt->base.base.target == PIPE_TEXTURE_3D;
      unsigned offset = tx->img.offset;
      unsigned z = tx->img.z;
      unsigned i;
      for (i = 0; i < box->depth; ++i) {
         nv30_transfer_rect(nv30, NEAREST, &tx->img, &tx->tmp);
         if (is_3d && mt->swizzled)
            tx->img.z++;
         else if (is_3d)
            tx->img.offset += mt->level[level].zslice_size;
         else
            tx->img.offset += mt->layer_size;
         tx->tmp.offset += tx->base.layer_stride;
      }
      tx->img.z = z;
      tx->img.offset = offset;
      tx->tmp.offset = 0;
   }

   if (tx->tmp.bo->map) {
      *ptransfer = &tx->base;
      return tx->tmp.bo->map;
   }

   if (usage & PIPE_MAP_READ)
      access |= NOUVEAU_BO_RD;
   if (usage & PIPE_MAP_WRITE)
      access |= NOUVEAU_BO_WR;

   ret = BO_MAP(nv30->base.screen, tx->tmp.bo, access, nv30->base.client);
   if (ret) {
      pipe_resource_reference(&tx->base.resource, NULL);
      FREE(tx);
      return NULL;
   }

   *ptransfer = &tx->base;
   return tx->tmp.bo->map;
}

void
nv30_miptree_transfer_unmap(struct pipe_context *pipe,
                            struct pipe_transfer *ptx)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   struct nv30_transfer *tx = nv30_transfer(ptx);
   struct nv30_miptree *mt = nv30_miptree(tx->base.resource);
   unsigned i;

   if (ptx->usage & PIPE_MAP_WRITE) {
      bool is_3d = mt->base.base.target == PIPE_TEXTURE_3D;
      for (i = 0; i < tx->base.box.depth; ++i) {
         nv30_transfer_rect(nv30, NEAREST, &tx->tmp, &tx->img);
         if (is_3d && mt->swizzled)
            tx->img.z++;
         else if (is_3d)
            tx->img.offset += mt->level[tx->base.level].zslice_size;
         else
            tx->img.offset += mt->layer_size;
         tx->tmp.offset += tx->base.layer_stride;
      }

      /* Allow the copies above to finish executing before freeing the source */
      nouveau_fence_work(nv30->base.fence,
                         nouveau_fence_unref_bo, tx->tmp.bo);
   } else {
      nouveau_bo_ref(NULL, &tx->tmp.bo);
   }
   pipe_resource_reference(&ptx->resource, NULL);
   FREE(tx);
}

struct pipe_resource *
nv30_miptree_create(struct pipe_screen *pscreen,
                    const struct pipe_resource *tmpl)
{
   struct nouveau_device *dev = nouveau_screen(pscreen)->device;
   struct nv30_miptree *mt = CALLOC_STRUCT(nv30_miptree);
   struct pipe_resource *pt = &mt->base.base;
   unsigned blocksz, size;
   unsigned w, h, d, l;
   int ret;

   switch (tmpl->nr_samples) {
   case 4:
      mt->ms_mode = 0x00004000;
      mt->ms_x = 1;
      mt->ms_y = 1;
      break;
   case 2:
      mt->ms_mode = 0x00003000;
      mt->ms_x = 1;
      mt->ms_y = 0;
      break;
   default:
      mt->ms_mode = 0x00000000;
      mt->ms_x = 0;
      mt->ms_y = 0;
      break;
   }

   *pt = *tmpl;
   pipe_reference_init(&pt->reference, 1);
   pt->screen = pscreen;

   w = pt->width0 << mt->ms_x;
   h = pt->height0 << mt->ms_y;
   d = (pt->target == PIPE_TEXTURE_3D) ? pt->depth0 : 1;
   blocksz = util_format_get_blocksize(pt->format);

   if ((pt->target == PIPE_TEXTURE_RECT) ||
       (pt->bind & PIPE_BIND_SCANOUT) ||
       !util_is_power_of_two_or_zero(pt->width0) ||
       !util_is_power_of_two_or_zero(pt->height0) ||
       !util_is_power_of_two_or_zero(pt->depth0) ||
       mt->ms_mode) {
      mt->uniform_pitch = util_format_get_nblocksx(pt->format, w) * blocksz;
      mt->uniform_pitch = align(mt->uniform_pitch, 64);
      if (pt->bind & PIPE_BIND_SCANOUT) {
         struct nv30_screen *screen = nv30_screen(pscreen);
         int pitch_align = MAX2(
               screen->eng3d->oclass >= NV40_3D_CLASS ? 1024 : 256,
               /* round_down_pow2(mt->uniform_pitch / 4) */
               1 << (util_last_bit(mt->uniform_pitch / 4) - 1));
         mt->uniform_pitch = align(mt->uniform_pitch, pitch_align);
      }
   }

   if (util_format_is_compressed(pt->format)) {
      // Compressed (DXT) formats are packed tightly. We don't mark them as
      // swizzled, since their layout is largely linear. However we do end up
      // omitting the LINEAR flag when texturing them, as the levels are not
      // uniformly sized (for POT sizes).
   } else if (!mt->uniform_pitch) {
      mt->swizzled = true;
   }

   /* NV3x has no linear DXT formats: the swizzled ones address a tightly
    * packed texture of 2^log2 size. Pad each level of a linear compressed
    * 1D/2D texture to the next power of two, so it can be sampled as such a
    * texture with the coordinates scaled to cover just the real texels.
    */
   mt->padded = mt->uniform_pitch &&
                util_format_is_compressed(pt->format) &&
                (pt->target == PIPE_TEXTURE_1D ||
                 pt->target == PIPE_TEXTURE_2D) &&
                nv30_screen(pscreen)->eng3d->oclass < NV40_3D_CLASS;

   size = 0;
   for (l = 0; l <= pt->last_level; l++) {
      struct nv30_miptree_level *lvl = &mt->level[l];
      unsigned nbx = util_format_get_nblocksx(pt->format, w);
      unsigned nby = util_format_get_nblocksy(pt->format, h);

      if (mt->padded) {
         nbx = util_next_power_of_two(nbx);
         nby = util_next_power_of_two(nby);
      }

      lvl->offset = size;
      lvl->pitch  = mt->padded ? 0 : mt->uniform_pitch;
      if (!lvl->pitch)
         lvl->pitch = nbx * blocksz;

      lvl->zslice_size = lvl->pitch * nby;
      size += lvl->zslice_size * d;

      w = u_minify(w, 1);
      h = u_minify(h, 1);
      d = u_minify(d, 1);
   }

   mt->layer_size = size;
   if (pt->target == PIPE_TEXTURE_CUBE) {
      if (!mt->uniform_pitch)
         mt->layer_size = align(mt->layer_size, 128);
      size = mt->layer_size * 6;
   }

   ret = nouveau_bo_new(dev, NOUVEAU_BO_VRAM, 256, size, NULL, &mt->base.bo);
   if (ret) {
      FREE(mt);
      return NULL;
   }

   mt->base.domain = NOUVEAU_BO_VRAM;
   return &mt->base.base;
}

struct pipe_resource *
nv30_miptree_from_handle(struct pipe_screen *pscreen,
                         const struct pipe_resource *tmpl,
                         struct winsys_handle *handle)
{
   struct nv30_miptree *mt;
   unsigned stride;

   /* only supports 2D, non-mipmapped textures for the moment */
   if ((tmpl->target != PIPE_TEXTURE_2D &&
        tmpl->target != PIPE_TEXTURE_RECT) ||
       tmpl->last_level != 0 ||
       tmpl->depth0 != 1 ||
       tmpl->array_size > 1)
      return NULL;

   mt = CALLOC_STRUCT(nv30_miptree);
   if (!mt)
      return NULL;

   mt->base.bo = nouveau_screen_bo_from_handle(pscreen, handle, &stride);
   if (mt->base.bo == NULL) {
      FREE(mt);
      return NULL;
   }

   mt->base.base = *tmpl;
   pipe_reference_init(&mt->base.base.reference, 1);
   mt->base.base.screen = pscreen;
   mt->uniform_pitch = stride;
   mt->level[0].pitch = mt->uniform_pitch;
   mt->level[0].offset = 0;

   /* no need to adjust bo reference count */
   return &mt->base.base;
}

/* Fill ns for the level and layers of tmpl. This neither allocates nor takes
 * a reference on pt, so it can fill a surface on the stack.
 */
void
nv30_miptree_surface_init(struct nv30_surface *ns, struct pipe_resource *pt,
                          const struct pipe_surface *tmpl)
{
   struct nv30_miptree *mt = nv30_miptree(pt); /* guaranteed */
   struct nv30_miptree_level *lvl = &mt->level[tmpl->level];
   struct pipe_surface *ps = &ns->base;

   ps->texture = pt;
   ps->format = tmpl->format;
   ps->level = tmpl->level;
   ps->first_layer = tmpl->first_layer;
   ps->last_layer = tmpl->last_layer;

   ns->width = u_minify(pt->width0, ps->level);
   ns->height = u_minify(pt->height0, ps->level);
   ns->depth = ps->last_layer - ps->first_layer + 1;
   ns->offset = layer_offset(pt, ps->level, ps->first_layer);
   if (mt->swizzled)
      ns->pitch = 4096; /* random, just something the hw won't reject.. */
   else
      ns->pitch = lvl->pitch;
}

static struct pipe_surface *
nv30_miptree_surface_new(struct pipe_context *pipe,
                         struct pipe_resource *pt,
                         const struct pipe_surface *tmpl)
{
   struct nv30_surface *ns = CALLOC_STRUCT(nv30_surface);

   if (!ns)
      return NULL;

   pipe_resource_reference(&ns->base.texture, pt);
   nv30_miptree_surface_init(ns, pt, tmpl);
   return &ns->base;
}

static void
nv30_miptree_surface_del(struct pipe_context *pipe, struct pipe_surface *ps)
{
   pipe_resource_reference(&ps->texture, NULL);
   FREE(ps);
}

void
nv30_framebuffer_init(struct pipe_context *pctx,
                      const struct pipe_framebuffer_state *fb,
                      struct pipe_surface **cbufs,
                      struct pipe_surface **zsbuf)
{
   return nv_framebuffer_init(pctx, fb, cbufs, zsbuf,
                              nv30_miptree_surface_new,
                              nv30_miptree_surface_del);
}
