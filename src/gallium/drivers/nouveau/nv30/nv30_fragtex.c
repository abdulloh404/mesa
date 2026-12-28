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

#include "util/format/format_utils.h"
#include "util/u_inlines.h"

#include "nv_object.xml.h"
#include "nv30/nv30-40_3d.xml.h"
#include "nv30/nv30_context.h"
#include "nv30/nv30_format.h"
#include "nv30/nv30_winsys.h"

#define NV30_TEX_SWIZZLE_S1__MASK                                        \
   (NV30_3D_TEX_SWIZZLE_S1_X__MASK | NV30_3D_TEX_SWIZZLE_S1_Y__MASK |    \
    NV30_3D_TEX_SWIZZLE_S1_Z__MASK | NV30_3D_TEX_SWIZZLE_S1_W__MASK)

/* Sampled as HILO16, a z24 texel doesn't come out of the TEX_SWIZZLE
 * source fields one byte per field: each 16-bit result is built from the
 * bytes picked by two of the fields. On an NV34, selecting Z, W, Z, W
 * gives the top 16 bits of depth in every component. The components that
 * select a constant in the high byte still get the constant.
 */
static u32
nv30_fragtex_swizzle_z24(u32 swz)
{
   return (swz & ~NV30_TEX_SWIZZLE_S1__MASK) |
          NV30_3D_TEX_SWIZZLE_S1_X_Z | NV30_3D_TEX_SWIZZLE_S1_Y_W |
          NV30_3D_TEX_SWIZZLE_S1_Z_Z | NV30_3D_TEX_SWIZZLE_S1_W_W;
}

/* Likewise, a z16 texel sampled as A16 gives all 16 bits of depth in every
 * component when they select X, Y, X, Y.
 */
static u32
nv30_fragtex_swizzle_z16(u32 swz)
{
   return (swz & ~NV30_TEX_SWIZZLE_S1__MASK) |
          NV30_3D_TEX_SWIZZLE_S1_X_X | NV30_3D_TEX_SWIZZLE_S1_Y_Y |
          NV30_3D_TEX_SWIZZLE_S1_Z_X | NV30_3D_TEX_SWIZZLE_S1_W_Y;
}

/* With those swizzles, the border color is read the same way as a texel:
 * z24 takes its top 16 bits and z16 its low 16 bits. Put the depth in
 * both halves.
 */
static u32
nv30_fragtex_border_depth(const struct nv30_sampler_state *ss)
{
   return _mesa_float_to_unorm(ss->pipe.border_color.f[0], 16) * 0x10001u;
}

/* The hardware swizzles the border color the way it swizzles a texel:
 * TEX_SWIZZLE has each output component read a texel component, and byte
 * n of TEX_BORDER_COLOR stands in for texel component n. Place each
 * component of the border color where the format, without the view's
 * swizzle, reads it, so that the border color only gets the view's
 * swizzle, as GL wants. When several components read the same texel
 * component, as for luminance formats, red wins.
 */
static u32
nv30_fragtex_border_color(const struct nv30_sampler_state *ss, u32 swz)
{
   /* TEX_SWIZZLE fields, in the order alpha, red, green, blue */
   static const unsigned comp[4] = { 3, 0, 1, 2 };
   u32 bcol = ss->bcol;

   /* alpha, blue, green, red, so that red is written last */
   for (unsigned n = 0; n < 4; n++) {
      unsigned i = (4 - n) & 3;
      unsigned src = (swz >> (8 + i * 2)) & 3;
      unsigned texel = 3 - ((swz >> (i * 2)) & 3);
      float c = ss->pipe.border_color.f[comp[i]];

      if (src != (NV30_3D_TEX_SWIZZLE_S0_X_S1 >>
                  NV30_3D_TEX_SWIZZLE_S0_X__SHIFT))
         continue;
      bcol &= ~(0xffu << (texel * 8));
      bcol |= (u32)float_to_ubyte(c) << (texel * 8);
   }
   return bcol;
}

/* Whether a 1D or 2D texture sampled with normalized coordinates is laid
 * out linearly, as NPOT ones are. NV30 can only sample those with the
 * linear (rect) formats, which take texel coordinates.
 */
bool
nv30_fragtex_is_linear(const struct pipe_sampler_view *sv,
                       const struct nv30_sampler_state *ss)
{
   if (ss->pipe.unnormalized_coords)
      return false;
   if (sv->texture->target != PIPE_TEXTURE_1D &&
       sv->texture->target != PIPE_TEXTURE_2D)
      return false;
   return nv30_miptree(sv->texture)->uniform_pitch != 0;
}

bool
nv30_fragtex_is_padded(const struct pipe_sampler_view *sv,
                       const struct nv30_sampler_state *ss)
{
   return nv30_fragtex_is_linear(sv, ss) && nv30_miptree(sv->texture)->padded;
}

void
nv30_fragtex_validate(struct nv30_context *nv30)
{
   struct pipe_screen *pscreen = &nv30->screen->base.base;
   struct nouveau_object *eng3d = nv30->screen->eng3d;
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   unsigned dirty = nv30->fragprog.dirty_samplers;

   while (dirty) {
      unsigned unit = ffs(dirty) - 1;
      struct nv30_sampler_view *sv = (void *)nv30->fragprog.textures[unit];
      struct nv30_sampler_state *ss = nv30->fragprog.samplers[unit];

      PUSH_RESET(push, BUFCTX_FRAGTEX(unit));

      if (ss && sv) {
         const struct nv30_texfmt *fmt = nv30_texfmt(pscreen, sv->pipe.format);
         struct pipe_resource *pt = sv->pipe.texture;
         struct nv30_miptree *mt = nv30_miptree(pt);
         unsigned min_lod, max_lod;
         u32 filter = sv->filt | (ss->filt & sv->filt_mask);
         u32 format = sv->fmt | ss->fmt;
         u32 enable = ss->en;
         u32 swz = sv->swz;
         u32 bcol = ss->bcol;
         u32 wrap = sv->wrap | (ss->wrap & sv->wrap_mask);

         /* The hardware picks the level from the laid out size of a scaled
          * up texture, so bias it back to the logical one. The bias is
          * 13 bits, signed, 8 of them fractional.
          */
         if (mt->resampled) {
            float scale = MAX2((float)mt->width / pt->width0,
                               (float)mt->height / pt->height0);
            int bias = util_sign_extend(filter & 0x1fff, 13) -
                       (int)(log2f(scale) * 256.0f);

            filter = (filter & ~0x1fff) | (bias & 0x1fff);
         }

         /* handle base_level when not using a mip filter, min/max level
          * is unfortunately ignored by the hardware otherwise
          */
         if (ss->pipe.min_mip_filter == PIPE_TEX_MIPFILTER_NONE) {
            if (sv->base_lod)
               filter += 0x00020000; /* N/L -> NMN/LMN */
            max_lod = sv->base_lod;
            min_lod = sv->base_lod;
            /* NV3x picks the min or mag filter from the clamped LOD, so
             * clamping it to 0 would always magnify. The non-mipmap min
             * filters only read the base level anyway.
             */
            if (!sv->base_lod && eng3d->oclass < NV40_3D_CLASS)
               max_lod = 15 << 8;
         } else {
            max_lod = MIN2(ss->max_lod + sv->base_lod, sv->high_lod);
            min_lod = MIN2(ss->min_lod + sv->base_lod, max_lod);
         }

         /* NV30 linear formats take texel coordinates, and the
          * fragment program scales normalized ones to match.
          */
         const bool rect = ss->pipe.unnormalized_coords ||
                           nv30_fragtex_is_linear(&sv->pipe, ss);
         unsigned offset = 0;
         u32 npot_size = sv->npot_size0;

         /* The rect formats can't be mipmapped, and NV30 rejects the
          * format with INVALID_STATE if the MIPMAP bit is set. Sample
          * the base level on its own.
          */
         if (rect && eng3d->oclass < NV40_3D_CLASS) {
            unsigned level = sv->pipe.u.tex.first_level;

            offset = mt->level[level].offset;
            npot_size = (u_minify(pt->width0, level) << 16) |
                        u_minify(pt->height0, level);
            format &= ~NV30_3D_TEX_FORMAT_MIPMAP;

            switch (filter & NV30_3D_TEX_FILTER_MIN__MASK) {
            case NV30_3D_TEX_FILTER_MIN_NEAREST_MIPMAP_NEAREST:
            case NV30_3D_TEX_FILTER_MIN_NEAREST_MIPMAP_LINEAR:
               filter &= ~NV30_3D_TEX_FILTER_MIN__MASK;
               filter |= NV30_3D_TEX_FILTER_MIN_NEAREST;
               break;
            case NV30_3D_TEX_FILTER_MIN_LINEAR_MIPMAP_NEAREST:
            case NV30_3D_TEX_FILTER_MIN_LINEAR_MIPMAP_LINEAR:
               filter &= ~NV30_3D_TEX_FILTER_MIN__MASK;
               filter |= NV30_3D_TEX_FILTER_MIN_LINEAR;
               break;
            default:
               break;
            }
            /* Leave the LOD free to choose the filter, as above. */
            min_lod = 0;
            max_lod = 15 << 8;

            if (nv30_fragtex_is_padded(&sv->pipe, ss)) {
               format &= ~(NV30_3D_TEX_FORMAT_BASE_SIZE_U__MASK |
                           NV30_3D_TEX_FORMAT_BASE_SIZE_V__MASK);
               format |= util_logbase2_ceil(u_minify(pt->width0, level)) <<
                         NV30_3D_TEX_FORMAT_BASE_SIZE_U__SHIFT;
               format |= util_logbase2_ceil(u_minify(pt->height0, level)) <<
                         NV30_3D_TEX_FORMAT_BASE_SIZE_V__SHIFT;

               /* The program already wrapped and clamped S and T, see
                * nv30_fragprog_wrap(). Filtering must not wrap around into
                * the padding.
                */
               if (ss->pipe.wrap_s != PIPE_TEX_WRAP_CLAMP_TO_BORDER) {
                  wrap &= ~NV30_3D_TEX_WRAP_S__MASK;
                  wrap |= NV30_3D_TEX_WRAP_S_CLAMP_TO_EDGE;
               }
               if (ss->pipe.wrap_t != PIPE_TEX_WRAP_CLAMP_TO_BORDER) {
                  wrap &= ~NV30_3D_TEX_WRAP_T__MASK;
                  wrap |= NV30_3D_TEX_WRAP_T_CLAMP_TO_EDGE;
               }
            }
         }

         if (eng3d->oclass >= NV40_3D_CLASS) {
            if (!util_format_is_depth_or_stencil(sv->pipe.format))
               bcol = nv30_fragtex_border_color(ss, sv->fmt_swz);

            /* this is a tad stupid of the hardware, but there's no non-rcomp
             * z16/z24 texture formats to be had, we have to suffer and lose
             * some precision to handle this case.
             */
            if (ss->pipe.compare_mode != PIPE_TEX_COMPARE_R_TO_TEXTURE) {
               if (fmt->nv40 == NV40_3D_TEX_FORMAT_FORMAT_Z16)
                  format |= NV40_3D_TEX_FORMAT_FORMAT_A8L8;
               else
               if (fmt->nv40 == NV40_3D_TEX_FORMAT_FORMAT_Z24)
                  format |= NV40_3D_TEX_FORMAT_FORMAT_A16L16;
               else
                  format |= fmt->nv40;
            } else {
               format |= fmt->nv40;
            }

            enable |= (min_lod << 19) | (max_lod << 7);
            enable |= NV40_3D_TEX_ENABLE_ENABLE;

            BEGIN_NV04(push, NV40_3D(TEX_SIZE1(unit)), 1);
            PUSH_DATA (push, sv->npot_size1);
         } else {
            bcol = nv30_fragtex_border_color(ss, sv->fmt_swz);

            /* this is a tad stupid of the hardware, but there's no non-rcomp
             * z16/z24 texture formats to be had, we have to suffer and lose
             * some precision to handle this case. HILO16 at least gives 16
             * bits of z24 and A16 all of z16, see nv30_fragtex_swizzle_z24()
             * and nv30_fragtex_swizzle_z16().
             */
            if (ss->pipe.compare_mode != PIPE_TEX_COMPARE_R_TO_TEXTURE) {
               if (fmt->nv30 == NV30_3D_TEX_FORMAT_FORMAT_Z16) {
                  if (!rect)
                     format |= NV30_3D_TEX_FORMAT_FORMAT_A16;
                  else
                     format |= NV30_3D_TEX_FORMAT_FORMAT_A16_RECT;
                  swz = nv30_fragtex_swizzle_z16(swz);
                  bcol = nv30_fragtex_border_depth(ss);
               } else
               if (fmt->nv30 == NV30_3D_TEX_FORMAT_FORMAT_Z24) {
                  if (!rect)
                     format |= NV30_3D_TEX_FORMAT_FORMAT_HILO16;
                  else
                     format |= NV30_3D_TEX_FORMAT_FORMAT_HILO16_RECT;
                  swz = nv30_fragtex_swizzle_z24(swz);
                  bcol = nv30_fragtex_border_depth(ss);
               } else {
                  if (!rect)
                     format |= fmt->nv30;
                  else
                     format |= fmt->nv30_rect;
               }
            } else {
               if (!rect)
                  format |= fmt->nv30;
               else
                  format |= fmt->nv30_rect;
            }

            enable |= NV30_3D_TEX_ENABLE_ENABLE;
            enable |= (min_lod << 18) | (max_lod << 6);
         }

         BEGIN_NV04(push, NV30_3D(TEX_OFFSET(unit)), 8);
         PUSH_MTHDl(push, NV30_3D(TEX_OFFSET(unit)), BUFCTX_FRAGTEX(unit),
                          mt->base.bo, offset, NOUVEAU_BO_VRAM | NOUVEAU_BO_RD);
         PUSH_MTHDs(push, NV30_3D(TEX_FORMAT(unit)), BUFCTX_FRAGTEX(unit),
                          mt->base.bo, format, NOUVEAU_BO_VRAM | NOUVEAU_BO_RD,
                          NV30_3D_TEX_FORMAT_DMA0,
                          NV30_3D_TEX_FORMAT_DMA1);
         PUSH_DATA (push, wrap);
         PUSH_DATA (push, enable);
         PUSH_DATA (push, swz);
         PUSH_DATA (push, filter);
         PUSH_DATA (push, npot_size);
         PUSH_DATA (push, bcol);
      } else {
         BEGIN_NV04(push, NV30_3D(TEX_ENABLE(unit)), 1);
         PUSH_DATA (push, 0);
      }

      dirty &= ~(1 << unit);
   }

   nv30->fragprog.dirty_samplers = 0;
}

/* Depends on both the program and the textures, so it's separate from
 * nv30_fragtex_validate().
 */
void
nv30_fragtex_validate_filter_opt(struct nv30_context *nv30)
{
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   const struct nv30_fragprog *fp = nv30->fragprog.program;
   unsigned n = MIN2(nv30->fragprog.num_textures, nv30->fragprog.num_samplers);

   for (unsigned unit = 0; unit < n; unit++) {
      const struct pipe_sampler_view *sv = nv30->fragprog.textures[unit];
      const struct nv30_sampler_state *ss = nv30->fragprog.samplers[unit];
      u32 opt = nv30->config.filter;

      if (!sv || !ss)
         continue;

      /* The LOD that NV34 computes for a cube map is up to about 0.2 too low,
       * and with exact trilinear filtering it selects the wrong nearest mip
       * level around the transitions. The binary driver's setting moves the
       * transitions enough to make up for that. A LOD from explicit
       * derivatives is right already.
       */
      if (nv30->screen->eng3d->oclass < NV40_3D_CLASS &&
          sv->texture->target == PIPE_TEXTURE_CUBE &&
          ss->pipe.min_mip_filter == PIPE_TEX_MIPFILTER_NEAREST &&
          !(fp && fp->txd_units & (1u << unit)))
         opt = NV40_3D_TEX_FILTER_OPTIMIZATION_TRILINEAR_HIGH_QUALITY;

      if (nv30->state.filter_opt[unit] == opt)
         continue;
      BEGIN_NV04(push, NV30_3D(TEX_FILTER_OPTIMIZATION(unit)), 1);
      PUSH_DATA (push, opt);
      nv30->state.filter_opt[unit] = opt;
   }
}

void
nv30_fragtex_sampler_states_bind(struct pipe_context *pipe,
                                 unsigned nr, void **hwcso)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   unsigned i;

   for (i = 0; i < nr; i++) {
      nv30->fragprog.samplers[i] = hwcso[i];
      nv30->fragprog.dirty_samplers |= (1 << i);
   }

   for (; i < nv30->fragprog.num_samplers; i++) {
      nv30->fragprog.samplers[i] = NULL;
      nv30->fragprog.dirty_samplers |= (1 << i);
   }

   nv30->fragprog.num_samplers = nr;
   nv30->dirty |= NV30_NEW_FRAGTEX;
}


/* The texture cache is not coherent with rendering. Re-emitting a
 * sampler's state drops its stale texels.
 */
void
nv30_fragtex_invalidate_fb(struct nv30_context *nv30,
                           const struct pipe_framebuffer_state *fb,
                           unsigned buffers)
{
   for (unsigned s = 0; s < nv30->fragprog.num_textures; s++) {
      struct pipe_sampler_view *view = nv30->fragprog.textures[s];
      bool hit = false;

      if (!view)
         continue;

      if (buffers & PIPE_CLEAR_COLOR) {
         for (unsigned i = 0; i < fb->nr_cbufs; i++)
            hit |= fb->cbufs[i].texture == view->texture;
      }
      if (buffers & PIPE_CLEAR_DEPTHSTENCIL)
         hit |= fb->zsbuf.texture == view->texture;

      if (hit) {
         nv30->fragprog.dirty_samplers |= (1 << s);
         nv30->dirty |= NV30_NEW_FRAGTEX;
      }
   }
}

void
nv30_fragtex_set_sampler_views(struct pipe_context *pipe, unsigned nr,
                               struct pipe_sampler_view **views)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   unsigned i;

   for (i = 0; i < nr; i++) {
      nouveau_bufctx_reset(nv30->bufctx, BUFCTX_FRAGTEX(i));
      pipe_sampler_view_reference(&nv30->fragprog.textures[i], views[i]);
      nv30->fragprog.dirty_samplers |= (1 << i);
   }

   for (; i < nv30->fragprog.num_textures; i++) {
      nouveau_bufctx_reset(nv30->bufctx, BUFCTX_FRAGTEX(i));
      pipe_sampler_view_reference(&nv30->fragprog.textures[i], NULL);
      nv30->fragprog.dirty_samplers |= (1 << i);
   }

   nv30->fragprog.num_textures = nr;
   nv30->dirty |= NV30_NEW_FRAGTEX;
}


static void
nv30_set_sampler_views(struct pipe_context *pipe, mesa_shader_stage shader,
                       unsigned start, unsigned nr,
                       unsigned unbind_num_trailing_slots,
                       struct pipe_sampler_view **views)
{
   assert(start == 0);
   switch (shader) {
   case MESA_SHADER_FRAGMENT:
      nv30_fragtex_set_sampler_views(pipe, nr, views);
      break;
   case MESA_SHADER_VERTEX:
      nv40_verttex_set_sampler_views(pipe, nr, views);
      break;
   default:
      ;
   }
}


void
nv30_fragtex_init(struct pipe_context *pipe)
{
   pipe->set_sampler_views = nv30_set_sampler_views;
}
