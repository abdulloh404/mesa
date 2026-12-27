/*
 * Copyright 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

/*
 * Context-scoped render-pass bounce buffers.
 *
 * NV50_3D rejects framebuffers combining a pitch-linear color RT with ZETA
 * (RT_LINEAR_WITH_ZETA) or mixing linear and tiled color RTs
 * (RT_TYPES_MISMATCH). Instead of attaching shadow storage to the linear
 * miptree, the context owns at most one tiled scratch surface per color slot.
 * While an incompatible framebuffer is bound, writes to linear attachments are
 * redirected into that scratch surface, which is lazily loaded from the linear
 * BO and resolved back on framebuffer change, flush, barriers and hazards.
 *
 * Invariant: bounce data is only ever loaded/dirty for resources attached to
 * nv50->framebuffer, so all hazard checks only need to look at those slots.
 */

#include "util/format/u_format.h"
#include "util/u_inlines.h"

#include "nv50/nv50_context.h"
#include "nv50/nv50_resource.h"

static inline bool
nv50_bounce_surface_eligible(const struct pipe_surface *ps)
{
   const struct nv50_miptree *mt = nv50_miptree(ps->texture);

   return ps->first_layer == ps->last_layer && !mt->layout_3d &&
          !mt->ms_mode;
}

static inline void
nv50_bounce_slot_dims(const struct pipe_framebuffer_state *fb, unsigned i,
                      unsigned *w, unsigned *h)
{
   const struct pipe_surface *ps = &fb->cbufs[i];

   *w = MIN2(fb->width, u_minify(ps->texture->width0, ps->level));
   *h = MIN2(fb->height, u_minify(ps->texture->height0, ps->level));
}

uint8_t
nv50_bounce_compute_needed_mask(const struct pipe_framebuffer_state *fb)
{
   uint8_t mask = 0;

   if (!nv50_fb_needs_tiled_cbufs(fb))
      return 0;

   for (unsigned i = 0; i < fb->nr_cbufs; ++i) {
      const struct pipe_surface *ps = &fb->cbufs[i];
      if (!ps->texture)
         continue;
      if (nouveau_bo_memtype(nv50_miptree(ps->texture)->base.bo))
         continue;
      if (!nv50_bounce_surface_eligible(ps))
         continue;
      mask |= 1 << i;
   }
   return mask;
}

/* A canonical, uncompressed, renderable format per block size. RT_FORMAT is
 * programmed from the attachment's surface format, and M2MF only cares about
 * cpp, so a scratch surface can be shared by all formats of equal size.
 */
static enum pipe_format
nv50_bounce_format(unsigned cpp)
{
   switch (cpp) {
   case 1: return PIPE_FORMAT_R8_UINT;
   case 2: return PIPE_FORMAT_R16_UINT;
   case 4: return PIPE_FORMAT_R32_UINT;
   case 8: return PIPE_FORMAT_R32G32_UINT;
   case 16: return PIPE_FORMAT_R32G32B32A32_UINT;
   default: return PIPE_FORMAT_NONE;
   }
}

/* Copy between the linear attachment of slot i and its bounce surface. */
static void
nv50_bounce_copy(struct nv50_context *nv50, unsigned i, bool to_bounce,
                 unsigned w, unsigned h)
{
   const struct pipe_surface *ps = &nv50->framebuffer.cbufs[i];
   struct nv50_miptree *lin = nv50_miptree(ps->texture);
   struct nv50_miptree *tiled = nv50_miptree(nv50->bounce_rt[i]);
   struct nv50_m2mf_rect lrect, trect;

   if (!w || !h)
      return;

   nv50_m2mf_rect_setup(&lrect, ps->texture, ps->level, 0, 0, ps->first_layer);
   nv50_m2mf_rect_setup(&trect, nv50->bounce_rt[i], 0, 0, 0, 0);

   if (to_bounce) {
      nv50_m2mf_transfer_rect(nv50, &trect, &lrect, w, h);
      nv50_resource_validate(nv50, &lin->base, NOUVEAU_BO_RD);
      nv50_resource_validate(nv50, &tiled->base, NOUVEAU_BO_WR);
   } else {
      nv50_m2mf_transfer_rect(nv50, &lrect, &trect, w, h);
      nv50_resource_validate(nv50, &tiled->base, NOUVEAU_BO_RD);
      nv50_resource_validate(nv50, &lin->base, NOUVEAU_BO_WR);
      nv50->dirty_3d |= NV50_NEW_3D_TEXTURES;
      nv50->dirty_cp |= NV50_NEW_CP_TEXTURES;
   }
}

static void
nv50_bounce_resolve_slot(struct nv50_context *nv50, unsigned i)
{
   assert(nv50->bounce_dirty_mask & (1 << i));
   assert(nv50->bounce_rt[i]);

   nv50_bounce_copy(nv50, i, false, nv50->bounce_w[i], nv50->bounce_h[i]);
   nv50->bounce_dirty_mask &= ~(1 << i);
}

void
nv50_bounce_resolve_all(struct nv50_context *nv50)
{
   uint8_t dirty = nv50->bounce_dirty_mask;

   while (dirty) {
      const unsigned i = ffs(dirty) - 1;
      dirty &= ~(1 << i);
      nv50_bounce_resolve_slot(nv50, i);
   }
}

static bool
nv50_bounce_ensure(struct nv50_context *nv50, unsigned i,
                   unsigned w, unsigned h)
{
   const struct pipe_surface *ps = &nv50->framebuffer.cbufs[i];
   const unsigned cpp = util_format_get_blocksize(ps->texture->format);
   struct pipe_resource *cur = nv50->bounce_rt[i];
   unsigned old_w = 0, old_h = 0;

   if (likely(cur && util_format_get_blocksize(cur->format) == cpp &&
              cur->width0 >= w && cur->height0 >= h))
      return true;

   if (cur && util_format_get_blocksize(cur->format) == cpp) {
      old_w = cur->width0;
      old_h = cur->height0;
   }

   /* Should not happen: continuation never extends past the loaded area,
    * which always fits in the current allocation. Be safe anyway.
    */
   if (nv50->bounce_dirty_mask & (1 << i))
      nv50_bounce_resolve_slot(nv50, i);
   nv50->bounce_loaded_mask &= ~(1 << i);

   pipe_resource_reference(&nv50->bounce_rt[i], NULL);
   nv50->dirty_3d |= NV50_NEW_3D_FRAMEBUFFER;

   const enum pipe_format format = nv50_bounce_format(cpp);
   if (format == PIPE_FORMAT_NONE)
      return false;

   /* Size to the whole attachment level (not just the active intersection)
    * and never shrink for the same cpp, to avoid reallocations when FB sizes
    * fluctuate.
    */
   struct pipe_resource templ = {
      .target = PIPE_TEXTURE_2D,
      .format = format,
      .width0 = MAX2(u_minify(ps->texture->width0, ps->level), old_w),
      .height0 = MAX2(u_minify(ps->texture->height0, ps->level), old_h),
      .depth0 = 1,
      .array_size = 1,
      .last_level = 0,
      .nr_samples = 0,
      .usage = PIPE_USAGE_DEFAULT,
      .bind = PIPE_BIND_RENDER_TARGET,
   };

   struct pipe_resource *res =
      nv50_miptree_create(&nv50->screen->base.base, &templ);
   if (res && !nouveau_bo_memtype(nv50_miptree(res)->base.bo))
      pipe_resource_reference(&res, NULL);

   nv50->bounce_rt[i] = res;
   return res != NULL;
}

void
nv50_bounce_prepare(struct nv50_context *nv50, uint8_t write_mask,
                    uint8_t full_overwrite_mask)
{
   const struct pipe_framebuffer_state *fb = &nv50->framebuffer;
   uint8_t needed = nv50->bounce_needed_mask;

   while (needed) {
      const unsigned i = ffs(needed) - 1;
      const uint8_t bit = 1 << i;
      unsigned w, h;

      needed &= ~bit;

      nv50_bounce_slot_dims(fb, i, &w, &h);

      if (!(nv50->bounce_loaded_mask & bit) ||
          w > nv50->bounce_w[i] || h > nv50->bounce_h[i]) {
         /* Loaded data (if any) does not cover the active area; make sure
          * the storage is large enough and reload below.
          */
         if (nv50->bounce_dirty_mask & bit)
            nv50_bounce_resolve_slot(nv50, i);
         nv50->bounce_loaded_mask &= ~bit;
      }

      if (!nv50_bounce_ensure(nv50, i, w, h))
         continue; /* nv50_validate_fb falls back */

      if (!(write_mask & bit))
         continue;

      if (!(nv50->bounce_loaded_mask & bit)) {
         if (!(full_overwrite_mask & bit))
            nv50_bounce_copy(nv50, i, true, w, h);
         nv50->bounce_w[i] = w;
         nv50->bounce_h[i] = h;
         nv50->bounce_loaded_mask |= bit;
      }
      nv50->bounce_dirty_mask |= bit;
   }
}

void
nv50_bounce_set_framebuffer(struct nv50_context *nv50,
                            const struct pipe_framebuffer_state *fb)
{
   const uint8_t new_needed = fb ? nv50_bounce_compute_needed_mask(fb) : 0;
   uint8_t active = nv50->bounce_loaded_mask | nv50->bounce_dirty_mask;

   while (active) {
      const unsigned i = ffs(active) - 1;
      const uint8_t bit = 1 << i;

      active &= ~bit;

      /* Same attachment stays bounced (e.g. only ZS changed, or the same FB
       * was re-bound): keep the loaded/dirty contents without a resolve.
       */
      if ((new_needed & bit) &&
          pipe_surface_equal(&nv50->framebuffer.cbufs[i], &fb->cbufs[i])) {
         unsigned w, h;
         nv50_bounce_slot_dims(fb, i, &w, &h);
         if (w <= nv50->bounce_w[i] && h <= nv50->bounce_h[i])
            continue;
      }

      if (nv50->bounce_dirty_mask & bit)
         nv50_bounce_resolve_slot(nv50, i);
      nv50->bounce_loaded_mask &= ~bit;
   }

   nv50->bounce_needed_mask = new_needed;
}

static inline uint8_t
nv50_bounce_slots_of(struct nv50_context *nv50, struct pipe_resource *res,
                     uint8_t mask)
{
   uint8_t slots = 0;

   while (mask) {
      const unsigned i = ffs(mask) - 1;
      mask &= ~(1 << i);
      if (nv50->framebuffer.cbufs[i].texture == res)
         slots |= 1 << i;
   }
   return slots;
}

void
nv50_bounce_resolve_resource_slow(struct nv50_context *nv50,
                                  struct pipe_resource *res)
{
   uint8_t slots = nv50_bounce_slots_of(nv50, res, nv50->bounce_dirty_mask);

   while (slots) {
      const unsigned i = ffs(slots) - 1;
      slots &= ~(1 << i);
      nv50_bounce_resolve_slot(nv50, i);
   }
}

void
nv50_bounce_write_resource_slow(struct nv50_context *nv50,
                                struct pipe_resource *res, bool full)
{
   uint8_t slots = nv50_bounce_slots_of(nv50, res,
                                        nv50->bounce_loaded_mask |
                                        nv50->bounce_dirty_mask);

   while (slots) {
      const unsigned i = ffs(slots) - 1;
      slots &= ~(1 << i);
      if (!full && (nv50->bounce_dirty_mask & (1 << i)))
         nv50_bounce_resolve_slot(nv50, i);
      nv50->bounce_dirty_mask &= ~(1 << i);
      nv50->bounce_loaded_mask &= ~(1 << i);
   }
}

void
nv50_bounce_invalidate_resource(struct nv50_context *nv50,
                                struct pipe_resource *res)
{
   if (likely(!nv50->bounce_needed_mask))
      return;

   uint8_t slots = nv50_bounce_slots_of(nv50, res, nv50->bounce_needed_mask);

   while (slots) {
      const unsigned i = ffs(slots) - 1;
      slots &= ~(1 << i);

      nv50->bounce_dirty_mask &= ~(1 << i);
      nv50->bounce_loaded_mask &= ~(1 << i);

      /* Contents are undefined: the next draw may skip loading. */
      unsigned w, h;
      nv50_bounce_slot_dims(&nv50->framebuffer, i, &w, &h);
      if (nv50->bounce_rt[i] &&
          util_format_get_blocksize(nv50->bounce_rt[i]->format) ==
          util_format_get_blocksize(res->format) &&
          nv50->bounce_rt[i]->width0 >= w &&
          nv50->bounce_rt[i]->height0 >= h) {
         nv50->bounce_w[i] = w;
         nv50->bounce_h[i] = h;
         nv50->bounce_loaded_mask |= 1 << i;
      }
   }
}

static void
nv50_bounce_resolve_bound_textures(struct nv50_context *nv50,
                                   unsigned start, unsigned end)
{
   for (unsigned s = start; s < end && nv50->bounce_dirty_mask; ++s) {
      for (unsigned t = 0; t < nv50->num_textures[s]; ++t) {
         struct pipe_sampler_view *sv = nv50->textures[s][t];
         if (sv && sv->texture)
            nv50_bounce_resolve_resource(nv50, sv->texture);
      }
   }
}

void
nv50_bounce_prepare_draw(struct nv50_context *nv50)
{
   uint8_t write_mask = 0;

   /* In-pass reads of a bounced attachment through a sampler. */
   nv50_bounce_resolve_bound_textures(nv50, 0, NV50_MAX_3D_SHADER_STAGES);

   if (!nv50->rast || !nv50->rast->pipe.rasterizer_discard) {
      const struct pipe_blend_state *blend =
         nv50->blend ? &nv50->blend->pipe : NULL;

      for (unsigned i = 0; i < nv50->framebuffer.nr_cbufs; ++i) {
         if (!blend) {
            write_mask |= 1 << i;
            continue;
         }
         const unsigned rt = blend->independent_blend_enable ? i : 0;
         if (blend->rt[rt].colormask)
            write_mask |= 1 << i;
      }
   }

   nv50_bounce_prepare(nv50, write_mask, 0);
}

void
nv50_bounce_prepare_compute(struct nv50_context *nv50)
{
   nv50_bounce_resolve_bound_textures(nv50, NV50_SHADER_STAGE_COMPUTE,
                                      NV50_MAX_SHADER_STAGES);

   uint16_t valid = nv50->images_valid;
   while (valid) {
      const unsigned i = ffs(valid) - 1;
      struct pipe_image_view *view = &nv50->images[i];

      valid &= ~(1 << i);
      if (!view->resource || view->resource->target == PIPE_BUFFER)
         continue;

      if (view->access & PIPE_IMAGE_ACCESS_WRITE)
         nv50_bounce_write_resource(nv50, view->resource, false);
      else
         nv50_bounce_resolve_resource(nv50, view->resource);
   }
}

void
nv50_bounce_fini(struct nv50_context *nv50)
{
   for (unsigned i = 0; i < PIPE_MAX_COLOR_BUFS; ++i)
      pipe_resource_reference(&nv50->bounce_rt[i], NULL);
   nv50->bounce_needed_mask = 0;
   nv50->bounce_loaded_mask = 0;
   nv50->bounce_dirty_mask = 0;
}
