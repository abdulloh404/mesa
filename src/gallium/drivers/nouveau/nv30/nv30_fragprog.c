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

#include "draw/draw_context.h"
#include "tgsi/tgsi_parse.h"
#include "nir/nir_to_tgsi.h"

#include "nv_object.xml.h"
#include "nv30/nv30-40_3d.xml.h"
#include "nv30/nv30_context.h"
#include "nv30/nv30_winsys.h"
#include "nv30/nvfx_shader.h"

static void
nv30_fragprog_upload(struct nv30_context *nv30)
{
   struct nouveau_context *nv = &nv30->base;
   struct nv30_fragprog *fp = nv30->fragprog.program;
   struct pipe_context *pipe = &nv30->base.pipe;

   if (unlikely(!fp->buffer))
      fp->buffer = pipe_buffer_create(pipe->screen, 0, 0, fp->insn_len * 4);

#if !UTIL_ARCH_BIG_ENDIAN
   pipe_buffer_write(pipe, fp->buffer, 0, fp->insn_len * 4, fp->insn);
#else
   {
      struct pipe_transfer *transfer;
      uint32_t *map;
      int i;

      map = pipe_buffer_map(pipe, fp->buffer,
                            PIPE_MAP_WRITE | PIPE_MAP_DISCARD_WHOLE_RESOURCE,
                            &transfer);
      for (i = 0; i < fp->insn_len; i++)
         *map++ = (fp->insn[i] >> 16) | (fp->insn[i] << 16);
      pipe_buffer_unmap(pipe, transfer);
   }
#endif

   if (nv04_resource(fp->buffer)->domain != NOUVEAU_BO_VRAM)
      nouveau_buffer_migrate(nv, nv04_resource(fp->buffer), NOUVEAU_BO_VRAM);
}

/* The coordinate scale for a texture unit: the texture size when the
 * texture is linear, so that the fragment program turns the normalized
 * coordinate into the texel coordinate that the linear formats take, the
 * fraction of the padding that the real texels cover when it is padded, and
 * 1.0 otherwise. nv30_fragtex_validate() picks the matching format.
 *
 * With lim, the clamp limits for a padded texture instead, see
 * NV30_FP_TEXCLAMP_BASE.
 */
static void
nv30_fragprog_texscale(struct nv30_context *nv30, unsigned unit, bool lim,
                       float *v)
{
   struct pipe_sampler_view *sv = unit < nv30->fragprog.num_textures ?
                                  nv30->fragprog.textures[unit] : NULL;
   struct nv30_sampler_state *ss = unit < nv30->fragprog.num_samplers ?
                                   nv30->fragprog.samplers[unit] : NULL;
   unsigned w, h, pw, ph;

   v[0] = v[1] = v[2] = v[3] = 1.0f;
   if (!sv || !ss || !nv30_fragtex_is_linear(sv, ss))
      return;

   /* nv30_fragtex_validate() samples only the base level */
   w = u_minify(sv->texture->width0, sv->u.tex.first_level);
   h = u_minify(sv->texture->height0, sv->u.tex.first_level);
   if (!nv30_fragtex_is_padded(sv, ss)) {
      if (!lim) {
         v[0] = w;
         v[1] = h;
      }
      return;
   }

   pw = util_next_power_of_two(w);
   ph = util_next_power_of_two(h);
   if (lim) {
      v[0] = (w - 0.5f) / pw;
      v[1] = (h - 0.5f) / ph;
      v[2] = (float)w / pw;
      v[3] = (float)h / ph;
   } else {
      v[0] = (float)w / pw;
      v[1] = (float)h / ph;
   }
}

/* The S and T coordinates that the fragment program wraps, see
 * nvfx_fp_tex_wrap(). The hardware only clamps linear textures, and it
 * clamps padded ones at the padding, so the program clamps those too.
 */
static void
nv30_fragprog_wrap(struct nv30_context *nv30, uint32_t *repeat,
                   uint32_t *mirror, uint32_t *clamp, uint32_t *border)
{
   unsigned n = MIN2(nv30->fragprog.num_textures, nv30->fragprog.num_samplers);

   /* two bits per unit in each mask */
   assert(n <= 16);

   *repeat = *mirror = *clamp = *border = 0;
   for (unsigned unit = 0; unit < n; unit++) {
      struct pipe_sampler_view *sv = nv30->fragprog.textures[unit];
      struct nv30_sampler_state *ss = nv30->fragprog.samplers[unit];
      unsigned wrap[2], axes;
      bool padded;

      if (!sv || !ss || !nv30_fragtex_is_linear(sv, ss))
         continue;
      padded = nv30_fragtex_is_padded(sv, ss);

      wrap[0] = ss->pipe.wrap_s;
      wrap[1] = ss->pipe.wrap_t;
      axes = sv->texture->target == PIPE_TEXTURE_1D ? 1 : 2;
      for (unsigned axis = 0; axis < axes; axis++) {
         uint32_t bit = 1u << (unit * 2 + axis);

         if (wrap[axis] == PIPE_TEX_WRAP_REPEAT)
            *repeat |= bit;
         else if (wrap[axis] == PIPE_TEX_WRAP_MIRROR_REPEAT)
            *mirror |= bit;

         if (!padded)
            continue;
         if (wrap[axis] == PIPE_TEX_WRAP_CLAMP_TO_BORDER)
            *border |= bit;
         else
            *clamp |= bit;
      }
   }
}

void
nv30_fragprog_validate(struct nv30_context *nv30)
{
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   struct nouveau_object *eng3d = nv30->screen->eng3d;
   struct nv30_fragprog *fp = nv30->fragprog.program;
   bool upload = false;
   uint32_t repeat, mirror, clamp, border;
   int i;

   if (eng3d->oclass < NV40_3D_CLASS) {
      nv30_fragprog_wrap(nv30, &repeat, &mirror, &clamp, &border);
      if (repeat != fp->wrap_repeat || mirror != fp->wrap_mirror ||
          clamp != fp->wrap_clamp || border != fp->wrap_border) {
         fp->wrap_repeat = repeat;
         fp->wrap_mirror = mirror;
         fp->wrap_clamp = clamp;
         fp->wrap_border = border;
         fp->translated = false;
         /* the size of the program changes */
         pipe_resource_reference(&fp->buffer, NULL);
      }
   }

   if (!fp->translated) {
      _nvfx_fragprog_translate(eng3d->oclass, fp, &nv30->base.debug);
      if (!fp->translated)
         return;

      upload = true;
   }

   /* update constants, also needs to be done on every fp switch as we
    * have no idea whether the constbuf changed in the meantime
    */
   for (i = 0; i < fp->nr_consts; i++) {
      unsigned off = fp->consts[i].offset;
      unsigned index = fp->consts[i].index;
      union { float f[4]; uint32_t u[4]; } scale;
      const uint32_t *data;

      if (index == NV30_FP_FACE_CONST) {
         scale.f[0] = nv30->state.face_back ? -1.0f : 1.0f;
         scale.f[1] = scale.f[2] = 0.0f;
         scale.f[3] = 1.0f;
         data = scale.u;
      } else if (index >= NV30_FP_TEXCLAMP_BASE) {
         nv30_fragprog_texscale(nv30, index - NV30_FP_TEXCLAMP_BASE, true,
                                scale.f);
         data = scale.u;
      } else if (index >= NV30_FP_TEXSCALE_BASE) {
         nv30_fragprog_texscale(nv30, index - NV30_FP_TEXSCALE_BASE, false,
                                scale.f);
         data = scale.u;
      } else if (nv30->fragprog.constbuf) {
         struct pipe_resource *constbuf = nv30->fragprog.constbuf;
         data = (uint32_t *)nv04_resource(constbuf)->data + index * 4;
      } else {
         continue;
      }

      if (!memcmp(&fp->insn[off], data, 4 * 4))
         continue;
      memcpy(&fp->insn[off], data, 4 * 4);
      upload = true;
   }

   if (upload)
      nv30_fragprog_upload(nv30);

   /* FP_ACTIVE_PROGRAM needs to be done again even if only the consts
    * were updated.  TEX_CACHE_CTL magic is not enough to convince the
    * GPU that it should re-read the fragprog from VRAM... sigh.
    */
   if (nv30->state.fragprog != fp || upload) {
      struct nv04_resource *r = nv04_resource(fp->buffer);

      if (!PUSH_SPACE(push, 8))
         return;
      PUSH_RESET(push, BUFCTX_FRAGPROG);

      BEGIN_NV04(push, NV30_3D(FP_ACTIVE_PROGRAM), 1);
      PUSH_RESRC(push, NV30_3D(FP_ACTIVE_PROGRAM), BUFCTX_FRAGPROG, r, 0,
                       NOUVEAU_BO_LOW | NOUVEAU_BO_RD | NOUVEAU_BO_OR,
                       NV30_3D_FP_ACTIVE_PROGRAM_DMA0,
                       NV30_3D_FP_ACTIVE_PROGRAM_DMA1);
      BEGIN_NV04(push, NV30_3D(FP_CONTROL), 1);
      PUSH_DATA (push, fp->fp_control);
      if (eng3d->oclass < NV40_3D_CLASS) {
         BEGIN_NV04(push, NV30_3D(FP_REG_CONTROL), 1);
         PUSH_DATA (push, 0x00010004);
         BEGIN_NV04(push, NV30_3D(TEX_UNITS_ENABLE), 1);
         PUSH_DATA (push, fp->texcoords);
      } else {
         BEGIN_NV04(push, SUBC_3D(0x0b40), 1);
         PUSH_DATA (push, 0x00000000);
      }

      nv30->state.fragprog = fp;
   }
}

static void *
nv30_fp_state_create(struct pipe_context *pipe,
                     const struct pipe_shader_state *cso)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   struct nv30_fragprog *fp = CALLOC_STRUCT(nv30_fragprog);
   if (!fp)
      return NULL;

   if (cso->type == PIPE_SHADER_IR_NIR) {
      fp->pipe.tokens = nir_to_tgsi(cso->ir.nir, pipe->screen);
   } else {
      assert(cso->type == PIPE_SHADER_IR_TGSI);
      /* we need to keep a local copy of the tokens */
      fp->pipe.tokens = tgsi_dup_tokens(cso->tokens);
   }

   tgsi_scan_shader(fp->pipe.tokens, &fp->info);

   // unfortunetly currently nv30 is switching between using hwtcl/swtcl during rendering
   // this is hack for being able to use shader-db with drm-shim
   if (debug_get_bool_option("NVFX_SHADER_STATS", false))
      _nvfx_fragprog_translate(nv30->screen->eng3d->oclass, fp, &nv30->base.debug);

   return fp;
}

static void
nv30_fp_state_delete(struct pipe_context *pipe, void *hwcso)
{
   struct nv30_fragprog *fp = hwcso;

   pipe_resource_reference(&fp->buffer, NULL);

   if (fp->draw)
      draw_delete_fragment_shader(nv30_context(pipe)->draw, fp->draw);

   FREE((void *)fp->pipe.tokens);
   FREE(fp->insn);
   FREE(fp->consts);
   FREE(fp);
}

static void
nv30_fp_state_bind(struct pipe_context *pipe, void *hwcso)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   struct nv30_fragprog *fp = hwcso;

   /* reset the bucftx so that we don't keep a dangling reference to the fp
    * code
    */
   if (fp != nv30->state.fragprog)
      nouveau_bufctx_reset(nv30->bufctx, BUFCTX_FRAGPROG);

   nv30->fragprog.program = fp;
   nv30->dirty |= NV30_NEW_FRAGPROG;
}

void
nv30_fragprog_init(struct pipe_context *pipe)
{
   pipe->create_fs_state = nv30_fp_state_create;
   pipe->bind_fs_state = nv30_fp_state_bind;
   pipe->delete_fs_state = nv30_fp_state_delete;
}
