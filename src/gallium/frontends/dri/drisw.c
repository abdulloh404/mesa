/**************************************************************************
 *
 * Copyright 2009, VMware, Inc.
 * All Rights Reserved.
 * Copyright 2010 George Sapountzis <gsapountzis@gmail.com>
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

#include "mesa_interface.h"
#include "git_sha1.h"
#include "util/format/u_format.h"
#include "util/detect_os.h"
#include "util/u_debug.h"
#include "util/u_memory.h"
#include "util/os_time.h"
#include "util/u_inlines.h"
#include "util/box.h"
#include "pipe/p_context.h"
#include "pipe-loader/pipe_loader.h"
#include "frontend/drisw_api.h"
#include "state_tracker/st_context.h"

#include "dri_screen.h"
#include "dri_context.h"
#include "dri_drawable.h"
#include "dri_helpers.h"
#include "dri_query_renderer.h"

#include "util/libsync.h"

#ifdef HAVE_LIBDRM
#include <xf86drm.h>
#endif

DEBUG_GET_ONCE_BOOL_OPTION(swrast_no_present, "SWRAST_NO_PRESENT", false);

static inline void
get_drawable_info(struct dri_drawable *drawable, int *x, int *y, int *w, int *h)
{
   const __DRIswrastLoaderExtension *loader = drawable->screen->loader.swrast;

   loader->getDrawableInfo(drawable, x, y, w, h,
                           drawable->loaderPrivate);
}

static void
drisw_put_image(struct dri_drawable *drawable, void *data, unsigned width, unsigned height)
{
   const __DRIswrastLoaderExtension *loader = drawable->screen->loader.swrast;

   loader->putImage(drawable, __DRI_SWRAST_IMAGE_OP_SWAP,
                    0, 0, width, height,
                    data, drawable->loaderPrivate);
}

static void
drisw_put_image2(struct dri_drawable *drawable, void *data, int x, int y,
                 unsigned width, unsigned height, unsigned stride)
{
   const __DRIswrastLoaderExtension *loader = drawable->screen->loader.swrast;

   loader->putImage2(drawable, __DRI_SWRAST_IMAGE_OP_SWAP,
                     x, y, width, height, stride,
                     data, drawable->loaderPrivate);
}

static void
drisw_put_image_shm(struct dri_drawable *drawable, int shmid, char *shmaddr,
                    unsigned offset, unsigned offset_x, int x, int y,
                    unsigned width, unsigned height, unsigned stride)
{
   const __DRIswrastLoaderExtension *loader = drawable->screen->loader.swrast;

   /* if we have the newer interface, don't have to add the offset_x here. */
   if (loader->putImageShm2)
     loader->putImageShm2(drawable, __DRI_SWRAST_IMAGE_OP_SWAP,
                          x, y, width, height, stride,
                          shmid, shmaddr, offset, drawable->loaderPrivate);
   else
     loader->putImageShm(drawable, __DRI_SWRAST_IMAGE_OP_SWAP,
                         x, y, width, height, stride,
                         shmid, shmaddr, offset + offset_x, drawable->loaderPrivate);
}

static inline void
get_image(struct dri_drawable *drawable, int x, int y, int width, int height, void *data)
{
   const __DRIswrastLoaderExtension *loader = drawable->screen->loader.swrast;

   loader->getImage(drawable, x, y, width, height,
                    data, drawable->loaderPrivate);
}

static inline void
get_image2(struct dri_drawable *drawable, int x, int y, int width, int height, int stride, void *data)
{
   const __DRIswrastLoaderExtension *loader = drawable->screen->loader.swrast;

   if (!loader->getImage2)
      return;

   loader->getImage2(drawable, x, y, width, height, stride,
                     data, drawable->loaderPrivate);
}

static inline bool
get_image_shm(struct dri_drawable *drawable, int x, int y, int width, int height,
              struct pipe_resource *res)
{
   const __DRIswrastLoaderExtension *loader = drawable->screen->loader.swrast;
   struct winsys_handle whandle;

   whandle.type = WINSYS_HANDLE_TYPE_SHMID;

   if (!loader->getImageShm)
      return false;

   if (!res->screen->resource_get_handle(res->screen, NULL, res, &whandle, PIPE_HANDLE_USAGE_FRAMEBUFFER_WRITE))
      return false;

   if (loader->getImageShm2)
      return loader->getImageShm2(drawable, x, y, width, height, whandle.handle, drawable->loaderPrivate);

   loader->getImageShm(drawable, x, y, width, height, whandle.handle, drawable->loaderPrivate);
   return true;
}

void
drisw_update_drawable_info(struct dri_drawable *drawable)
{
   int x, y;

   get_drawable_info(drawable, &x, &y, &drawable->w, &drawable->h);
}

static void
drisw_get_image(struct dri_drawable *drawable,
                int x, int y, unsigned width, unsigned height, unsigned stride,
                void *data)
{
   int draw_x, draw_y, draw_w, draw_h;

   get_drawable_info(drawable, &draw_x, &draw_y, &draw_w, &draw_h);
   get_image2(drawable, x, y, draw_w, draw_h, stride, data);
}

#if DETECT_OS_APPLE

/* Number of buffers in a ring.  Three keep the GPU from waiting on the display server while it reads a buffer. */
#define DRISW_SHARED_RING_BUFFERS 3

/*
 * The loader shares the memory of the buffers with the display server.  The GPU copies each frame into one of them,
 * so the CPU does not touch the pixels.
 */
struct drisw_shared_ring {
   void *loader_ring;
   unsigned width, height;
   enum pipe_format format;
   struct pipe_resource *buffers[DRISW_SHARED_RING_BUFFERS];
};

static void
drisw_shared_ring_destroy(struct dri_drawable *drawable)
{
   struct drisw_shared_ring *ring = drawable->shared_ring;

   if (!ring)
      return;

   for (unsigned i = 0; i < DRISW_SHARED_RING_BUFFERS; i++)
      pipe_resource_reference(&ring->buffers[i], NULL);
   if (ring->loader_ring)
      drawable->screen->loader.shared_surface->destroy(ring->loader_ring);
   FREE(ring);
   drawable->shared_ring = NULL;
}

static enum dri_shared_surface_status
drisw_shared_ring_create(struct dri_drawable *drawable, const struct pipe_resource *ptex)
{
   struct dri_screen *screen = drawable->screen;
   struct pipe_screen *pscreen = screen->base.screen;
   const struct dri_shared_surface_loader *loader = screen->loader.shared_surface;
   struct dri_shared_buffer buffers[DRISW_SHARED_RING_BUFFERS];
   struct drisw_shared_ring *ring = CALLOC_STRUCT(drisw_shared_ring);
   enum dri_shared_surface_status status = DRI_SHARED_SURFACE_FAILED;

   if (!ring)
      return status;
   drawable->shared_ring = ring;
   ring->width = ptex->width0;
   ring->height = ptex->height0;
   ring->format = ptex->format;

   status = loader->create(ring->width, ring->height, DRISW_SHARED_RING_BUFFERS, buffers, drawable->loaderPrivate,
                           &ring->loader_ring);
   if (status != DRI_SHARED_SURFACE_OK || !ring->loader_ring) {
      status = status == DRI_SHARED_SURFACE_OK ? DRI_SHARED_SURFACE_FAILED : status;
      goto fail;
   }

   for (unsigned i = 0; i < DRISW_SHARED_RING_BUFFERS; i++) {
      struct pipe_resource templ;

      /* The copy writes tightly packed rows. */
      if (buffers[i].stride != ring->width * util_format_get_blocksize(ring->format))
         goto fail;

      memset(&templ, 0, sizeof(templ));
      templ.target = PIPE_BUFFER;
      templ.format = PIPE_FORMAT_R8_UNORM;
      templ.width0 = buffers[i].size;
      templ.height0 = 1;
      templ.depth0 = 1;
      templ.array_size = 1;
      ring->buffers[i] = pscreen->resource_from_user_memory(pscreen, &templ, buffers[i].map);
      if (!ring->buffers[i])
         goto fail;
   }
   return DRI_SHARED_SURFACE_OK;

fail:
   drisw_shared_ring_destroy(drawable);
   return status == DRI_SHARED_SURFACE_OK ? DRI_SHARED_SURFACE_FAILED : status;
}

/* True when a frame of ptex can go through the ring. */
static bool
drisw_shared_ring_wanted(const struct dri_drawable *drawable, const struct pipe_resource *ptex)
{
   return drawable->screen->shared_surface_present && !drawable->shared_ring_unsupported &&
          !drawable->shared_ring_failed &&
          ptex->target == PIPE_TEXTURE_2D && ptex->nr_samples <= 1 &&
          (ptex->format == PIPE_FORMAT_B8G8R8A8_UNORM || ptex->format == PIPE_FORMAT_B8G8R8X8_UNORM);
}

/*
 * Copy the frame into a buffer of the ring and hand the buffer to the loader.  Return false when the loader cannot
 * present this way.  The caller then presents through the screen.
 */
static bool
drisw_shared_ring_present(struct pipe_context *pipe, struct dri_drawable *drawable, struct pipe_resource *ptex,
                          unsigned nrects, struct pipe_box *sub_box)
{
   struct dri_screen *screen = drawable->screen;
   struct pipe_screen *pscreen = screen->base.screen;
   struct drisw_shared_ring *ring = drawable->shared_ring;
   unsigned damage[4] = {0, 0, 0, 0};

   /* A frame of another size, or a frame after the delay, asks the loader again. */
   if (drawable->shared_ring_failed &&
       (drawable->shared_ring_failed_width != ptex->width0 || drawable->shared_ring_failed_height != ptex->height0 ||
        os_time_get_nano() >= drawable->shared_ring_retry_ns))
      drawable->shared_ring_failed = false;

   if (!drisw_shared_ring_wanted(drawable, ptex))
      return false;

   /* A resize makes a ring of the new size. */
   if (ring && (ring->width != ptex->width0 || ring->height != ptex->height0 || ring->format != ptex->format)) {
      drisw_shared_ring_destroy(drawable);
      ring = NULL;
   }

   if (!ring) {
      enum dri_shared_surface_status status = drisw_shared_ring_create(drawable, ptex);

      if (status != DRI_SHARED_SURFACE_OK) {
         if (status == DRI_SHARED_SURFACE_PENDING) {
            /* The loader keeps its own state for the drawable.  This frame goes through the screen. */
         } else if (status == DRI_SHARED_SURFACE_UNSUPPORTED) {
            drawable->shared_ring_unsupported = true;
         } else {
            /* The delay doubles with each failure in a row, from 1 s to 30 s.  A new ring for each swap would ask the
             * loader for fresh cookies each time. */
            unsigned shift = MIN2(drawable->shared_ring_failures, 5);

            drawable->shared_ring_failed = true;
            drawable->shared_ring_failed_width = ptex->width0;
            drawable->shared_ring_failed_height = ptex->height0;
            drawable->shared_ring_retry_ns = os_time_get_nano() + MIN2(1000000000ll << shift, 30000000000ll);
            drawable->shared_ring_failures++;
         }
         return false;
      }
      drawable->shared_ring_failures = 0;
      ring = drawable->shared_ring;
   }

   unsigned index = screen->loader.shared_surface->acquire(ring->loader_ring);
   struct pipe_box box;
   u_box_2d(0, 0, ptex->width0, ptex->height0, &box);
   pipe->resource_copy_region(pipe, ring->buffers[index], 0, 0, 0, 0, ptex, 0, &box);

   /* The display server reads the buffer when it gets the request, so the GPU must be done with it. */
   struct pipe_fence_handle *fence = NULL;
   pipe->flush(pipe, &fence, 0);
   pscreen->fence_finish(pscreen, pipe, fence, OS_TIMEOUT_INFINITE);
   pscreen->fence_reference(pscreen, &fence, NULL);

   if (nrects && sub_box) {
      /* The loader clips the damage to the surface. */
      damage[0] = MAX2(sub_box->x, 0);
      damage[1] = MAX2(sub_box->y, 0);
      damage[2] = sub_box->width;
      damage[3] = sub_box->height;
   }
   screen->loader.shared_surface->present(ring->loader_ring, index, damage[0], damage[1], damage[2], damage[3]);
   return true;
}

void
drisw_destroy_drawable(struct dri_drawable *drawable)
{
   drisw_shared_ring_destroy(drawable);
}

#else

static inline bool
drisw_shared_ring_wanted(const struct dri_drawable *drawable, const struct pipe_resource *ptex)
{
   return false;
}

static inline bool
drisw_shared_ring_present(struct pipe_context *pipe, struct dri_drawable *drawable, struct pipe_resource *ptex,
                          unsigned nrects, struct pipe_box *sub_box)
{
   return false;
}

void
drisw_destroy_drawable(struct dri_drawable *drawable)
{
}

#endif /* DETECT_OS_APPLE */

static inline void
drisw_present_texture(struct pipe_context *pipe, struct dri_drawable *drawable,
                      struct pipe_resource *ptex, unsigned nrects, struct pipe_box *sub_box)
{
   struct dri_screen *screen = drawable->screen;

   if (screen->swrast_no_present)
      return;

   if (drisw_shared_ring_present(pipe, drawable, ptex, nrects, sub_box))
      return;

   screen->base.screen->flush_frontbuffer(screen->base.screen, pipe, ptex, 0, 0, drawable, nrects, sub_box);
}

static inline void
drisw_invalidate_drawable(struct dri_drawable *drawable)
{
   drawable->texture_stamp = drawable->lastStamp - 1;

   p_atomic_inc(&drawable->base.stamp);
}

static inline void
drisw_copy_to_front(struct pipe_context *pipe,
                    struct dri_drawable *drawable,
                    struct pipe_resource *ptex,
                    int nboxes, struct pipe_box *boxes)
{
   drisw_present_texture(pipe, drawable, ptex, nboxes, boxes);

   drisw_invalidate_drawable(drawable);
}

/*
 * Backend functions for pipe_frontend_drawable and swap_buffers.
 */

void
drisw_swap_buffers(struct dri_drawable *drawable, int nrects, const int *rects)
{
   /* Damage regions still require us to update the whole front buffer
    * in case the compositor doesn't obey them, so we will just ignore
    * the passed in damage regions and swap the whole buffer
    */
   (void)nrects;
   (void)rects;

   struct dri_context *ctx = dri_get_current();
   struct dri_screen *screen = drawable->screen;
   struct pipe_resource *ptex;

   if (!ctx)
      return;

   /* Wait for glthread to finish because we can't use pipe_context from
    * multiple threads.
    */
   _mesa_glthread_finish(ctx->st->ctx);

   ptex = drawable->textures[ST_ATTACHMENT_BACK_LEFT];

   if (ptex) {
      struct pipe_fence_handle *fence = NULL;

      if (ctx->hud)
         hud_run(ctx->hud, ctx->st->cso_context, ptex);

      st_context_flush(ctx->st, ST_FLUSH_FRONT, &fence, NULL, NULL);

      if (drawable->stvis.samples > 1) {
         /* Resolve the back buffer. */
         dri_pipe_blit(ctx->st->pipe,
                       drawable->textures[ST_ATTACHMENT_BACK_LEFT],
                       drawable->msaa_textures[ST_ATTACHMENT_BACK_LEFT]);
      }

      /* A ring present waits for the fence of its own copy, which the GPU runs after this work. */
      if (!drisw_shared_ring_wanted(drawable, ptex))
         screen->base.screen->fence_finish(screen->base.screen, ctx->st->pipe,
                                           fence, OS_TIMEOUT_INFINITE);
      screen->base.screen->fence_reference(screen->base.screen, &fence, NULL);
      drisw_copy_to_front(ctx->st->pipe, drawable, ptex, 0, NULL);
      drawable->buffer_age = 1;

      /* TODO: remove this if the framebuffer state doesn't change. */
      st_context_invalidate_state(ctx->st, ST_INVALIDATE_FB_STATE);
   }
}

static void
drisw_copy_sub_buffer(struct dri_drawable *drawable, int x, int y,
                      int w, int h)
{
   struct dri_context *ctx = dri_get_current();
   struct dri_screen *screen = drawable->screen;
   struct pipe_resource *ptex;
   struct pipe_box box;
   if (!ctx)
      return;

   ptex = drawable->textures[ST_ATTACHMENT_BACK_LEFT];

   if (ptex) {
      /* Wait for glthread to finish because we can't use pipe_context from
       * multiple threads.
       */
      _mesa_glthread_finish(ctx->st->ctx);

      struct pipe_fence_handle *fence = NULL;

      st_context_flush(ctx->st, ST_FLUSH_FRONT, &fence, NULL, NULL);

      screen->base.screen->fence_finish(screen->base.screen, ctx->st->pipe,
                                        fence, OS_TIMEOUT_INFINITE);
      screen->base.screen->fence_reference(screen->base.screen, &fence, NULL);

      if (drawable->stvis.samples > 1) {
         /* Resolve the back buffer. */
         dri_pipe_blit(ctx->st->pipe,
                       drawable->textures[ST_ATTACHMENT_BACK_LEFT],
                       drawable->msaa_textures[ST_ATTACHMENT_BACK_LEFT]);
      }

      u_box_2d(x, drawable->h - y - h, w, h, &box);
      drisw_present_texture(ctx->st->pipe, drawable, ptex, 1, &box);
   }
}

bool
drisw_flush_frontbuffer(struct dri_context *ctx,
                        struct dri_drawable *drawable,
                        enum st_attachment_type statt)
{
   struct pipe_resource *ptex;

   if (!ctx || statt != ST_ATTACHMENT_FRONT_LEFT)
      return false;

   /* Wait for glthread to finish because we can't use pipe_context from
    * multiple threads.
    */
   _mesa_glthread_finish(ctx->st->ctx);

   if (drawable->stvis.samples > 1) {
      /* Resolve the front buffer. */
      dri_pipe_blit(ctx->st->pipe,
                    drawable->textures[ST_ATTACHMENT_FRONT_LEFT],
                    drawable->msaa_textures[ST_ATTACHMENT_FRONT_LEFT]);
   }
   ptex = drawable->textures[statt];

   if (ptex) {
      drisw_copy_to_front(ctx->st->pipe, ctx->draw, ptex, 0, NULL);
   }

   return true;
}

/**
 * Allocate framebuffer attachments.
 *
 * During fixed-size operation, the function keeps allocating new attachments
 * as they are requested. Unused attachments are not removed, not until the
 * framebuffer is resized or destroyed.
 */
void
drisw_allocate_textures(struct dri_context *stctx,
                        struct dri_drawable *drawable,
                        const enum st_attachment_type *statts,
                        unsigned count)
{
   struct dri_screen *screen = drawable->screen;
   const __DRIswrastLoaderExtension *loader = drawable->screen->loader.swrast;
   struct pipe_resource templ;
   unsigned width, height;
   bool resized;
   unsigned i;
   const __DRIimageLoaderExtension *image = screen->loader.image;
   struct __DRIimageList images;
   bool imported_buffers = true;

   /* Wait for glthread to finish because we can't use pipe_context from
    * multiple threads.
    */
   _mesa_glthread_finish(stctx->st->ctx);

   /* First try to get the buffers from the loader */
   if (image) {
      if (!dri_image_drawable_get_buffers(drawable, &images,
                                          statts, count))
         imported_buffers = false;
   }

   width  = drawable->w;
   height = drawable->h;

   resized = (drawable->old_w != width ||
              drawable->old_h != height);

   /* remove outdated textures */
   if (resized) {
      for (i = 0; i < ST_ATTACHMENT_COUNT; i++) {
         pipe_resource_reference(&drawable->textures[i], NULL);
         pipe_resource_reference(&drawable->msaa_textures[i], NULL);
      }
      drawable->buffer_age = 0;
   }

   memset(&templ, 0, sizeof(templ));
   templ.target = screen->target;
   templ.width0 = width;
   templ.height0 = height;
   templ.depth0 = 1;
   templ.array_size = 1;
   templ.last_level = 0;

   if (imported_buffers && image) {
      dri_drawable_bind_images(stctx, drawable, &images);

      /* Note: if there is both a back and a front buffer,
       * then they have the same size.
       */
      templ.width0 = drawable->w;
      templ.height0 = drawable->h;

      dri_drawable_allocate_msaa_textures(stctx, drawable, statts, count,
                                          &templ);
   } else {
      for (i = 0; i < count; i++) {
         enum pipe_format format;
         unsigned bind;

         /* the texture already exists or not requested */
         if (drawable->textures[statts[i]])
            continue;

         dri_drawable_get_format(drawable, statts[i], &format, &bind);

         /* if we don't do any present, no need for display targets */
         if (statts[i] != ST_ATTACHMENT_DEPTH_STENCIL && !screen->swrast_no_present)
            bind |= PIPE_BIND_DISPLAY_TARGET;

         if (format == PIPE_FORMAT_NONE)
            continue;

         templ.format = format;
         templ.bind = bind;
         templ.nr_samples = 0;
         templ.nr_storage_samples = 0;

         if (statts[i] == ST_ATTACHMENT_FRONT_LEFT &&
                    screen->base.screen->resource_create_front &&
                    loader->getImage2) {
            drawable->textures[statts[i]] =
               screen->base.screen->resource_create_front(screen->base.screen, &templ, (const void *)drawable);
         } else
            drawable->textures[statts[i]] =
               screen->base.screen->resource_create(screen->base.screen, &templ);

         if (drawable->stvis.samples > 1) {
            templ.bind = templ.bind &
               ~(PIPE_BIND_SCANOUT | PIPE_BIND_SHARED | PIPE_BIND_DISPLAY_TARGET);
            templ.nr_samples = drawable->stvis.samples;
            templ.nr_storage_samples = drawable->stvis.samples;
            drawable->msaa_textures[statts[i]] =
               screen->base.screen->resource_create(screen->base.screen, &templ);

            dri_pipe_blit(stctx->st->pipe,
                          drawable->msaa_textures[statts[i]],
                          drawable->textures[statts[i]]);
         }
      }
   }

   drawable->old_w = width;
   drawable->old_h = height;
}

void
drisw_update_tex_buffer(struct dri_drawable *drawable,
                        struct dri_context *ctx,
                        struct pipe_resource *res)
{
   struct st_context *st_ctx = (struct st_context *)ctx->st;
   struct pipe_context *pipe = st_ctx->pipe;
   struct pipe_transfer *transfer;
   char *map;
   int x, y, w, h;
   int ximage_stride, line;
   int cpp = util_format_get_blocksize(res->format);

   /* Wait for glthread to finish because we can't use pipe_context from
    * multiple threads.
    */
   _mesa_glthread_finish(ctx->st->ctx);

   get_drawable_info(drawable, &x, &y, &w, &h);

   map = pipe_texture_map(pipe, res,
                           0, 0, // level, layer,
                           PIPE_MAP_WRITE,
                           x, y, w, h, &transfer);

   /* Copy the Drawable content to the mapped texture buffer */
   if (!get_image_shm(drawable, x, y, w, h, res))
      get_image(drawable, x, y, w, h, map);

   /* The pipe transfer has a pitch rounded up to the nearest 64 pixels.
      get_image() has a pitch rounded up to 4 bytes.  */
   ximage_stride = ((w * cpp) + 3) & -4;
   for (line = h-1; line; --line) {
      memmove(&map[line * transfer->stride],
              &map[line * ximage_stride],
              ximage_stride);
   }

   pipe_texture_unmap(pipe, transfer);
}

/*
 * Backend function for init_screen.
 */

static const struct drisw_loader_funcs drisw_lf = {
   .get_image = drisw_get_image,
   .put_image = drisw_put_image,
   .put_image2 = drisw_put_image2
};

static const struct drisw_loader_funcs drisw_shm_lf = {
   .get_image = drisw_get_image,
   .put_image = drisw_put_image,
   .put_image2 = drisw_put_image2,
   .put_image_shm = drisw_put_image_shm
};

struct pipe_screen *
drisw_init_screen(struct dri_screen *screen, bool driver_name_is_inferred)
{
   const __DRIswrastLoaderExtension *loader = screen->loader.swrast;
   struct pipe_screen *pscreen = NULL;
   const struct drisw_loader_funcs *lf = &drisw_lf;

   if (!loader) {
      fprintf(stderr, "mesa: swrast interface not found\n");
      return NULL;
   }

   screen->swrast_no_present = debug_get_option_swrast_no_present();

   if (loader->putImageShm)
      lf = &drisw_shm_lf;

   bool success = false;
#ifdef HAVE_DRISW_KMS
   if (screen->fd != -1)
      success = pipe_loader_sw_probe_kms(&screen->dev, screen->fd);
#endif
#if DETECT_OS_APPLE
   /* Vulkan has no X11 surface on macOS, so zink renders and the result is copied to the window.  The loader
    * decides. */
   const bool want_zink = screen->loader.zink;
#else
   const bool want_zink = false;
#endif
   if (!success && want_zink)
      success = pipe_loader_sw_probe_dri_zink(&screen->dev, lf);
   else if (!success)
      success = pipe_loader_sw_probe_dri(&screen->dev, lf);

   if (success)
      pscreen = pipe_loader_create_screen(screen->dev, driver_name_is_inferred);

#if DETECT_OS_APPLE
   /* Only zink can copy a texture into imported host memory. */
   screen->shared_surface_present = pscreen && want_zink && !screen->swrast_no_present &&
                                    screen->loader.shared_surface &&
                                    screen->loader.shared_surface->version >= DRI_SHARED_SURFACE_LOADER_VERSION &&
                                    pscreen->caps.resource_from_user_memory;
#endif

   return pscreen;
}

/* swrast copy sub buffer entrypoint. */
void
driswCopySubBuffer(struct dri_drawable *drawable, int x, int y, int w, int h)
{
   assert(drawable->screen->loader.swrast);

   drisw_copy_sub_buffer(drawable, x, y, w, h);
}

/* vim: set sw=3 ts=8 sts=3 expandtab: */
