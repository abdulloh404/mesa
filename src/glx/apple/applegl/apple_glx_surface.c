/*
 Copyright (c) 2009 Apple Inc.
 
 Permission is hereby granted, free of charge, to any person
 obtaining a copy of this software and associated documentation files
 (the "Software"), to deal in the Software without restriction,
 including without limitation the rights to use, copy, modify, merge,
 publish, distribute, sublicense, and/or sell copies of the Software,
 and to permit persons to whom the Software is furnished to do so,
 subject to the following conditions:
 
 The above copyright notice and this permission notice shall be
 included in all copies or substantial portions of the Software.
 
 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 NONINFRINGEMENT.  IN NO EVENT SHALL THE ABOVE LISTED COPYRIGHT
 HOLDER(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
 WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 DEALINGS IN THE SOFTWARE.
 
 Except as contained in this notice, the name(s) of the above
 copyright holders shall not be used in advertising or otherwise to
 promote the sale, use or other dealings in this Software without
 prior written authorization.
*/
#include <assert.h>
#include <poll.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <CoreGraphics/CGGeometry.h>
#include <CoreGraphics/CGError.h>
#include "glxclient.h"
#include "apple_glx.h"
#include "appledri.h"
#include "apple_glx_drawable.h"
#include "apple_glx_surface_mask.h"
#include "apple_cgl.h"
#include "apple_glx_iosurface.h"

static bool surface_make_current(struct apple_glx_context *ac,
                                 struct apple_glx_drawable *d);

static void surface_destroy(Display * dpy, struct apple_glx_drawable *d);

static void candidate_drop(struct apple_glx_surface *s);


static struct apple_glx_drawable_callbacks callbacks = {
   .type = APPLE_GLX_DRAWABLE_SURFACE,
   .make_current = surface_make_current,
   .destroy = surface_destroy
};

static void
update_viewport_and_scissor(Display * dpy, GLXDrawable drawable)
{
   Window root;
   int x, y;
   unsigned int width = 0, height = 0, bd, depth;

   XGetGeometry(dpy, drawable, &root, &x, &y, &width, &height, &bd, &depth);

   apple_glapi_oglfw_viewport_scissor(0, 0, width, height);
}

/* Workaround for a macOS 26 bug.  See https://gitlab.freedesktop.org/mesa/mesa/-/work_items/16523
 *
 * SkyLight on macOS 26 and later places the layer of an OpenGL surface at the bottom of the window each time
 * CGLUpdateContext() binds the surface.  It skips a set of the same bounds after that.  A move of one pixel and
 * back makes SkyLight place the layer from the real bounds.  The moves change nothing when SkyLight already places
 * the layer correctly.  Call this after xp_update_gl_context() and after xp_attach_gl_context().  The move blanks
 * the layer until the next flush, so the function flushes the drawable.
 */
/* These CoreGraphics functions are not public API, so no header declares them.  The workaround for the macOS 26 bug
 * needs them.
 */
extern CGError CGSGetSurfaceBounds(uint32_t cid, uint32_t wid, uint32_t sid, CGRect *bounds);
extern CGError CGSMoveSurface(uint32_t cid, uint32_t wid, uint32_t sid, CGPoint location);
extern CGError CGSGetWindowBounds(uint32_t cid, uint32_t wid, CGRect *bounds);

void
apple_glx_surface_fix_position(const struct apple_glx_surface *s, CGLContextObj context_obj)
{
   if (__builtin_available(macOS 26.0, *)) {
      xp_client_id cid;
      CGRect bounds, window_bounds;

      if (!apple_glx_os_workarounds_enabled())
         return;

      cid = apple_glx_get_client_id();
      if (cid == 0)
         return;

      /* The client does not know the bounds.  The server sets them. */
      if (CGSGetSurfaceBounds(cid, s->key[0], s->key[1], &bounds) != kCGErrorSuccess ||
          bounds.size.width <= 0 || bounds.size.height <= 0)
         return;

      /* SkyLight puts the layer at the window bottom.  That is correct when the surface touches the window bottom. */
      if (CGSGetWindowBounds(cid, s->key[0], &window_bounds) == kCGErrorSuccess &&
          bounds.origin.y + bounds.size.height == window_bounds.size.height)
         return;

      CGSMoveSurface(cid, s->key[0], s->key[1], CGPointMake(bounds.origin.x, bounds.origin.y + 1));
      CGSMoveSurface(cid, s->key[0], s->key[1], bounds.origin);
      apple_cgl.flush_drawable(context_obj);
   }
}

void
apple_glx_surface_update_context(const struct apple_glx_surface *s, CGLContextObj context_obj, bool in_handler)
{
   void *token;

   /* The backing of an IOSurface surface is private and never moves.  Only its size changes. */
   if (s->iosurface != NULL) {
      apple_glx_iosurface_update(context_obj);
      return;
   }

   token = apple_glx_surface_mask_begin();

   xp_update_gl_context(context_obj);
   apple_glx_surface_mask_end(s->uid, token, in_handler);

   /* Mask the layer before the flush in apple_glx_surface_fix_position() shows the frame. */
   apple_glx_surface_fix_position(s, context_obj);
}

static bool
surface_make_current(struct apple_glx_context *ac,
                     struct apple_glx_drawable *d)
{
   struct apple_glx_surface *s = &d->types.surface;
   xp_error error;
   void *token;

   assert(APPLE_GLX_DRAWABLE_SURFACE == d->type);

   apple_glx_log_debug("%s: ac->context_obj %p s->surface_id %u",
                       __func__, (void *) ac->context_obj, s->surface_id);

   if (s->iosurface != NULL) {
      if (!apple_glx_iosurface_attach(s->iosurface, ac->context_obj))
         return true;
      goto attached;
   }

   token = apple_glx_surface_mask_begin();
   error = xp_attach_gl_context(ac->context_obj, s->surface_id);
   apple_glx_surface_mask_end(s->uid, token, false);

   if (error) {
      fprintf(stderr, "error: xp_attach_gl_context returned: %d\n", error);
      return true;
   }

   /* Each bind places the layer at the window bottom, and a child window can get no change notification after it. */
   apple_glx_surface_fix_position(s, ac->context_obj);

attached:
   if (!ac->made_current) {
      /* 
       * The first time a new context is made current the glViewport
       * and glScissor should be updated.
       */
      update_viewport_and_scissor(ac->drawable->display,
                                  ac->drawable->drawable);
      ac->made_current = true;
   }

   apple_glx_log_debug("%s: drawable 0x%lx", __func__, d->drawable);

   return false;
}

static void
surface_destroy(Display * dpy, struct apple_glx_drawable *d)
{
   struct apple_glx_surface *s = &d->types.surface;

   apple_glx_log_debug("%s: s->surface_id %u", __func__, s->surface_id);

   /* A ring that waits for its registration, or that waits for the switch.  The registry drops its cookie. */
   if (s->candidate != NULL)
      candidate_drop(s);

   if (s->iosurface != NULL) {
      /* The server drops the shared surface with the destroy request.  The ring goes after that. */
      if (!s->pending_destroy)
         XAppleDRIDestroySurface(d->display, s->screen, d->drawable);

      apple_glx_iosurface_destroy(s->iosurface);
      s->iosurface = NULL;
      return;
   }

   apple_glx_surface_mask_forget(s->uid);

   xp_error error = xp_destroy_surface(s->surface_id);

   if (error) {
      fprintf(stderr, "xp_destroy_surface error: %d\n", (int) error);
   }

   /* 
    * Check if this surface destroy came from the surface being destroyed
    * on the server.  If s->pending_destroy is true, then it did, and 
    * we don't want to try to destroy the surface on the server.
    */
   if (!s->pending_destroy) {
      /*
       * Warning: this causes other routines to be called (potentially)
       * from surface_notify_handler.  It's probably best to not have
       * any locks at this point locked.
       */
      XAppleDRIDestroySurface(d->display, DefaultScreen(d->display),
                              d->drawable);

      apple_glx_log_debug("%s: destroyed a surface for drawable 0x%lx uid %u",
                          __func__, d->drawable, s->uid);
   }
}

/* Return false if the window has gone. */
static bool
get_window_size(Display * dpy, Drawable drawable, unsigned int *width, unsigned int *height)
{
   Window root;
   int x, y;
   unsigned int border, depth;

   if (!XGetGeometry(dpy, drawable, &root, &x, &y, width, height, &border, &depth))
      return false;

   if (*width == 0)
      *width = 1;
   if (*height == 0)
      *height = 1;

   return true;
}

/* Send CreateSharedSurface with the cookie of the registered buffers.  Return true on success. */
static bool
send_shared_surface(Display * dpy, int screen, Drawable drawable, xp_client_id id,
                    struct apple_glx_iosurface *io, const unsigned char *cookie, unsigned int *uid)
{
   unsigned int width, height;

   apple_glx_iosurface_get_size(io, &width, &height);

   *uid = 0;
   if (!XAppleDRICreateSharedSurface(dpy, screen, drawable, id, cookie, width, height,
                                     APPLE_GLX_IOSURFACE_NBUFFERS, QuartzDRISharedSurfaceFormatBGRA8, uid) ||
       *uid == 0) {
      apple_glx_iosurface_discard_cookie(io, cookie);
      return false;
   }

   apple_glx_iosurface_set_uid(io, *uid);
   return true;
}

enum registration_result {
   REGISTRATION_DONE,
   REGISTRATION_PENDING,
   REGISTRATION_UNAVAILABLE,   /* the registry did not answer */
   REGISTRATION_FAILED,        /* the server did not take the ring */
};

/* Make the server show the ring.  The registry answers later than the call that starts the registration, and this
 * function never waits for it.  The caller holds the lock of GLX.  It starts the registration, or reads the answer and
 * sends the request, so each call does the next step.
 */
static enum registration_result
create_shared_surface(Display * dpy, int screen, Drawable drawable, xp_client_id id,
                      struct apple_glx_iosurface *io, unsigned int *uid)
{
   unsigned char cookie[APPLE_GLX_IOSURFACE_COOKIE_SIZE];

   switch (apple_glx_iosurface_registration_state(io)) {
   case APPLE_GLX_IOSURFACE_REGISTRATION_NONE:
      apple_glx_iosurface_begin_registration(io);
      return REGISTRATION_PENDING;

   case APPLE_GLX_IOSURFACE_REGISTRATION_PENDING:
      return REGISTRATION_PENDING;

   case APPLE_GLX_IOSURFACE_REGISTRATION_FAILED:
      apple_glx_iosurface_take_cookie(io, cookie);
      return REGISTRATION_UNAVAILABLE;

   case APPLE_GLX_IOSURFACE_REGISTRATION_READY:
      break;
   }

   if (!apple_glx_iosurface_take_cookie(io, cookie))
      return REGISTRATION_UNAVAILABLE;

   return send_shared_surface(dpy, screen, drawable, id, io, cookie, uid) ? REGISTRATION_DONE : REGISTRATION_FAILED;
}

/* Make the server show the layer of the ring, with the cookie of its registration.  Return true on success.  The server
 * then reads no buffer of the ring.
 */
static bool
create_hosted_surface(Display * dpy, int screen, Drawable drawable, xp_client_id id,
                      struct apple_glx_iosurface *io, const unsigned char *cookie, unsigned int *uid)
{
   unsigned int width, height, display, scale;

   apple_glx_iosurface_get_size(io, &width, &height);

   *uid = 0;
   if (!XAppleDRICreateHostedSurface(dpy, screen, drawable, id, cookie, width, height, uid) || *uid == 0) {
      apple_glx_iosurface_discard_cookie(io, cookie);
      apple_glx_iosurface_unhost_layer(io);
      return false;
   }

   apple_glx_iosurface_set_uid(io, *uid);

   /* The first Changed event came before the reply, when no ring had the uid. */
   if (XAppleDRIGetSurfaceDisplay(*uid, &display, &scale))
      apple_glx_iosurface_set_display(io, display, scale);
   return true;
}

/* Send the request that makes the server show the ring. */
static bool
ring_send_request(Display * dpy, int screen, Drawable drawable, xp_client_id id, struct apple_glx_iosurface *io,
                  const unsigned char *cookie, unsigned int *uid)
{
   if (apple_glx_iosurface_is_hosted(io))
      return create_hosted_surface(dpy, screen, drawable, id, io, cookie, uid);

   return send_shared_surface(dpy, screen, drawable, id, io, cookie, uid);
}

/* Show a buffer that holds a frame.  Return false if the buffer did not go out. */
static bool
ring_present_buffer(Display * dpy, int screen, Drawable drawable, struct apple_glx_iosurface *io, int index)
{
   if (apple_glx_iosurface_is_hosted(io))
      return apple_glx_iosurface_present_hosted(io, index);

   return XAppleDRIPresentSharedSurface(dpy, screen, drawable, index, 0, 0, 0, 0, 0);
}

/* Keep the frames to the display. */
static void
ring_pace(struct apple_glx_context *ac, struct apple_glx_iosurface *io)
{
   GLint interval = 0;

   /* The layer waits for the display in nextDrawable, so a hosted surface needs no pacing here. */
   if (apple_glx_iosurface_is_hosted(io))
      return;

   apple_cgl.get_parameter(ac->context_obj, kCGLCPSwapInterval, &interval);
   apple_glx_iosurface_throttle(io, interval);
}

/* The server accepts a shared surface only for a window of this client. */
static bool
is_own_window(Display * dpy, Drawable drawable)
{
   struct _XDisplay *priv = (struct _XDisplay *) dpy;

   return (drawable & ~priv->resource_mask) == priv->resource_base;
}

/* A drawable starts on the legacy transport.  A ring registers in the background, and the drawable switches to it at a
 * swap, when the cookie is ready.  No call waits for the registry.  A failure of the registration or of the server
 * starts the next try after a delay that doubles from 1 s to 30 s, and a success resets it.
 */
#define RING_RETRY_NS 1000000000ull
#define RING_RETRY_MAX_NS 30000000000ull

static uint64_t
ring_retry_delay(unsigned failures)
{
   uint64_t delay = RING_RETRY_NS << (failures > 6 ? 5 : failures - 1);

   return delay > RING_RETRY_MAX_NS ? RING_RETRY_MAX_NS : delay;
}

static void
note_ring_failure(struct apple_glx_surface *s, unsigned width, unsigned height)
{
   s->ring_failures++;
   s->ring_retry_at = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) + ring_retry_delay(s->ring_failures);
   s->ring_failed_width = width;
   s->ring_failed_height = height;
}

static void
candidate_register(struct apple_glx_surface *s, struct apple_glx_iosurface *io)
{
   if (s->candidate_hosted)
      apple_glx_iosurface_begin_hosted_registration(io);
   else
      apple_glx_iosurface_begin_registration(io);
}

/* Make the ring of a drawable on the legacy transport and start its registration.  The call returns at once. */
static void
candidate_start(Display * dpy, struct apple_glx_drawable *d, xp_client_id id)
{
   struct apple_glx_surface *s = &d->types.surface;
   unsigned int width, height;
   struct apple_glx_iosurface *io;

   if (!get_window_size(dpy, d->drawable, &width, &height))
      return;

   io = apple_glx_iosurface_create(dpy, id, width, height);
   if (io == NULL) {
      note_ring_failure(s, width, height);
      return;
   }

   /* A server that did not take the layer gets the surfaces. */
   s->candidate_hosted = !s->prefer_shared && apple_glx_layerhost_enabled();
   candidate_register(s, io);
   s->candidate = io;
}

static void
candidate_drop(struct apple_glx_surface *s)
{
   /* The ring ends the registration, and the registry drops a cookie that is ready or that comes later. */
   apple_glx_iosurface_destroy(s->candidate);
   s->candidate = NULL;
}

bool
apple_glx_surface_upgrade_begin(Display * dpy, struct apple_glx_context *ac, struct apple_glx_upgrade *up)
{
   struct apple_glx_drawable *d = ac->drawable;
   struct apple_glx_surface *s;
   struct apple_glx_iosurface *io;
   unsigned int width, height, ring_width, ring_height;
   xp_client_id id;
   bool destroyed;
   int index;

   up->active = false;
   if (d == NULL || d->type != APPLE_GLX_DRAWABLE_SURFACE || !apple_glx_iosurface_enabled())
      return false;

   s = &d->types.surface;
   if (s->iosurface != NULL)
      return false;

   d->lock(d);
   destroyed = s->pending_destroy;
   d->unlock(d);
   if (destroyed || !is_own_window(dpy, d->drawable))
      return false;

   io = s->candidate;
   if (io == NULL) {
      id = apple_glx_get_client_id();
      if (id != 0 && clock_gettime_nsec_np(CLOCK_UPTIME_RAW) >= s->ring_retry_at)
         candidate_start(dpy, d, id);
      return false;
   }

   switch (apple_glx_iosurface_registration_state(io)) {
   case APPLE_GLX_IOSURFACE_REGISTRATION_PENDING:
      return false;

   case APPLE_GLX_IOSURFACE_REGISTRATION_READY:
      break;

   default:
      /* The registry did not answer, or it refused.  The take logs the error. */
      apple_glx_iosurface_take_cookie(io, up->cookie);
      if (s->candidate_hosted) {
         /* The layer did not register.  The surfaces can. */
         s->candidate_hosted = false;
         candidate_register(s, io);
         return false;
      }
      apple_glx_iosurface_get_size(io, &width, &height);
      candidate_drop(s);
      note_ring_failure(s, width, height);
      return false;
   }

   /* The switch replaces the surface that the contexts use, so it waits for a drawable with one context. */
   if (apple_glx_context_drawable_users(d) != 1)
      return false;

   /* The cookie names surfaces of the size that the window had when the ring was made. */
   if (!get_window_size(dpy, d->drawable, &width, &height))
      return false;
   apple_glx_iosurface_get_size(io, &ring_width, &ring_height);
   if (width != ring_width || height != ring_height) {
      if (apple_glx_iosurface_resize(io, width, height))
         candidate_register(s, io);
      else
         candidate_drop(s);
      return false;
   }

   if (!apple_glx_iosurface_take_cookie(io, up->cookie))
      goto fail;

   /* The frame that the legacy surface shows next goes into the ring too, so the window keeps its content. */
   index = apple_glx_iosurface_acquire(io);
   if (index < 0) {
      apple_glx_iosurface_discard_cookie(io, up->cookie);
      goto fail;
   }

   if (!apple_glx_iosurface_blit(io, ac->context_obj, &ac->iosurface_gl, ac->double_buffered, index)) {
      apple_glx_iosurface_release(io, index);
      apple_glx_iosurface_discard_cookie(io, up->cookie);
      goto fail;
   }

   up->index = index;
   up->active = true;
   return true;

fail:
   /* The GL objects of the context belong to the candidate. */
   if (ac->iosurface_gl != NULL) {
      apple_glx_iosurface_gl_free(ac->iosurface_gl, true);
      ac->iosurface_gl = NULL;
   }
   candidate_drop(s);
   note_ring_failure(s, width, height);
   return false;
}

static bool
create_legacy_surface(Display * dpy, int screen, struct apple_glx_drawable *d, xp_client_id id);

/* Remove the legacy surface of a drawable.  The server accepts a shared surface only for a window that has no other
 * surface.
 */
static void
legacy_surface_remove(Display * dpy, struct apple_glx_drawable *d)
{
   struct apple_glx_surface *s = &d->types.surface;

   apple_glx_surface_mask_forget(s->uid);
   /* The events of the old surface find no drawable. */
   s->uid = 0;

   if (xp_destroy_surface(s->surface_id))
      apple_glx_log_error("%s: xp_destroy_surface failed", __func__);
   s->surface_id = 0;

   XAppleDRIDestroySurface(dpy, s->screen, d->drawable);
}

void
apple_glx_surface_upgrade_commit(Display * dpy, struct apple_glx_context *ac, struct apple_glx_upgrade *up)
{
   struct apple_glx_drawable *d = ac->drawable;
   struct apple_glx_surface *s = &d->types.surface;
   struct apple_glx_iosurface *io = s->candidate;
   xp_client_id id = apple_glx_get_client_id();
   unsigned int uid, width, height;
   bool hosted;

   apple_glx_iosurface_get_size(io, &width, &height);

   /* The legacy surface has shown the frame.  The ring shows it from now on. */
   legacy_surface_remove(dpy, d);

   hosted = apple_glx_iosurface_is_hosted(io);
   if (!ring_send_request(dpy, s->screen, d->drawable, id, io, up->cookie, &uid)) {
      /* The window has no surface.  Make the legacy one again, and try the ring later. */
      /* A server that did not take the layer gets the surfaces. */
      s->prefer_shared = s->prefer_shared || hosted;
      apple_glx_iosurface_release(io, up->index);
      apple_glx_iosurface_gl_free(ac->iosurface_gl, true);
      ac->iosurface_gl = NULL;
      candidate_drop(s);
      note_ring_failure(s, width, height);
      if (create_legacy_surface(dpy, s->screen, d, id))
         apple_glx_log_error("%s: cannot make the legacy surface again for drawable 0x%lx", __func__, d->drawable);
      else
         surface_make_current(ac, d);
      return;
   }

   if (!ring_present_buffer(dpy, s->screen, d->drawable, io, up->index))
      apple_glx_iosurface_release(io, up->index);

   d->lock(d);
   s->iosurface = io;
   s->candidate = NULL;
   s->uid = uid;
   s->ring_failures = 0;
   d->unlock(d);

   if (surface_make_current(ac, d))
      apple_glx_log_error("%s: cannot attach the ring to the context", __func__);

   apple_glx_log_debug("%s: drawable 0x%lx uses a shared surface with uid %u", __func__, d->drawable, uid);
}

/* Return true if an error occurred. */
static bool
create_legacy_surface(Display * dpy, int screen, struct apple_glx_drawable *d, xp_client_id id)
{
   struct apple_glx_surface *s = &d->types.surface;
   unsigned int key[2];

   apple_glx_legacy_surface_prepare(dpy);

   if (XAppleDRICreateSurface(dpy, screen, d->drawable, id, key, &s->uid)) {
      xp_error error;

      apple_glx_surface_mask_register(s->uid);

      error = xp_import_surface(key, &s->surface_id);

      if (error) {
         fprintf(stderr, "error: xp_import_surface returned: %d\n", error);
         return true;
      }

      s->key[0] = key[0];
      s->key[1] = key[1];

      apple_glx_log_debug("%s: created a surface for drawable 0x%lx with uid %u",
                          __func__, d->drawable, s->uid);
      return false;             /*success */
   }

   return true;                 /* unable to create a surface. */
}

/* Return true if an error occurred.  The caller holds the lock of GLX, so the function never waits for the registry:
 * the drawable starts on the legacy transport, and a swap switches it to the ring.
 */
static bool
create_surface(Display * dpy, int screen, struct apple_glx_drawable *d)
{
   struct apple_glx_surface *s = &d->types.surface;
   xp_client_id id;

   id = apple_glx_get_client_id();
   if (0 == id)
      return true;

   assert(None != d->drawable);

   s->pending_destroy = false;
   s->iosurface = NULL;
   s->candidate = NULL;
   s->screen = screen;
   s->ring_failures = 0;
   s->ring_retry_at = 0;

   if (create_legacy_surface(dpy, screen, d, id))
      return true;

   if (apple_glx_iosurface_enabled() && is_own_window(dpy, d->drawable))
      candidate_start(dpy, d, id);

   return false;
}

/* Return true if an error occurred. */
/* This returns a referenced object via resultptr. */
bool
apple_glx_surface_create(Display * dpy, int screen,
                         GLXDrawable drawable,
                         struct apple_glx_drawable ** resultptr)
{
   struct apple_glx_drawable *d;

   apple_glx_surface_reap();

   if (apple_glx_drawable_create(dpy, screen, drawable, &d, &callbacks))
      return true;

   /* apple_glx_drawable_create creates a locked and referenced object. */

   if (create_surface(dpy, screen, d)) {
      d->unlock(d);
      d->destroy(d);
      return true;
   }

   *resultptr = d;

   d->unlock(d);

   return false;
}

/*
 * All surfaces are reference counted, and surfaces are only created
 * when the window is made current.  When all contexts no longer reference
 * a surface drawable the apple_glx_drawable gets destroyed, and thus
 * its surface is destroyed.  
 *
 * However we can make the destruction occur a bit sooner by setting
 * pending_destroy, which is then checked for in glViewport by
 * apple_glx_context_update.
 */
void
apple_glx_surface_destroy(unsigned int uid)
{
   struct apple_glx_drawable *d;

   d = apple_glx_drawable_find_by_uid(uid, APPLE_GLX_DRAWABLE_REFERENCE
                                      | APPLE_GLX_DRAWABLE_LOCK);

   if (d) {
      d->types.surface.pending_destroy = true;

      /* The handler of the event runs with the display lock held.  The teardown of a ring waits for the GPU and calls
       * the window server, so a drawable with a ring waits for apple_glx_surface_reap().
       */
      if (d->types.surface.iosurface != NULL) {
         d->types.surface.destroy_deferred = true;
         d->release(d);
         d->unlock(d);
         return;
      }

      d->release(d);

      /* 
       * We release 2 references to the surface.  One was acquired by
       * the find, and the other was leftover from a context, or 
       * the surface being displayed, so the destroy() will decrease it
       * once more.
       *
       * If the surface is in a context, it will take one d->destroy(d);
       * to actually destroy it when the pending_destroy is processed
       * by a glViewport callback (see apple_glx_context_update()).
       */
      if (!d->destroy(d)) {
          /* apple_glx_drawable_find_by_uid returns a locked drawable */
          d->unlock(d);
      }
   }
}

void
apple_glx_surface_reap(void)
{
   struct apple_glx_drawable *d;

   while ((d = apple_glx_drawable_find_deferred_destroy()) != NULL) {
      /* The same two releases as for a destroy without a ring: one for the lookup and one for the display. */
      d->release(d);
      if (!d->destroy(d)) {
         /* apple_glx_drawable_find_deferred_destroy returns a locked drawable */
         d->unlock(d);
      }
   }
}

/* IOSurface transport */

void
apple_glx_surface_buffer_idle(Display * dpy, unsigned int uid, unsigned int index)
{
   /* The event is for the ring of a drawable, or for a ring that a resize replaced.  The lookup tells which. */
   apple_glx_iosurface_buffer_idle(dpy, uid, index);
}

/* Replace the backing and the ring for the new size, and tell the server.  The caller holds the lock of the ring and
 * the lock of GLX, so the function does not wait for the registry: a call starts the registration, and the next calls
 * (the next swaps) read the answer and send the request.  The drawable shows no new frame until then.  If the server
 * does not take the new ring, the uid stays 0, and check_size_locked() asks again later.
 */
static void
resize_locked(Display * dpy, struct apple_glx_context *ac, struct apple_glx_drawable *d, unsigned int width,
              unsigned int height)
{
   struct apple_glx_surface *s = &d->types.surface;
   unsigned int uid = 0, old_width, old_height;
   enum registration_result result;

   apple_glx_iosurface_get_size(s->iosurface, &old_width, &old_height);

   /* A ring of the right size that waits for its registration keeps its surfaces: a new size would end the
    * registration. */
   if ((width != old_width || height != old_height) && !apple_glx_iosurface_resize(s->iosurface, width, height)) {
      apple_glx_log_error("%s: cannot resize to %ux%u", __func__, width, height);
      return;
   }

   /* The server follows the window, and the layer took the new size.  The hosted surface stays. */
   if (apple_glx_iosurface_is_hosted(s->iosurface)) {
      apple_glx_context_drawable_resized(d, ac);
      return;
   }

   result = create_shared_surface(dpy, s->screen, d->drawable, apple_glx_get_client_id(), s->iosurface, &uid);

   d->lock(d);
   if (result == REGISTRATION_DONE) {
      s->uid = uid;
      s->ring_failures = 0;
   }
   else if (result != REGISTRATION_PENDING) {
      note_ring_failure(s, width, height);
   }
   d->unlock(d);

   apple_glx_context_drawable_resized(d, ac);
}

/* True if a drawable without a ring can ask the server for one now: after the delay, or for a new window size. */
static bool
ring_retry_allowed(struct apple_glx_surface *s)
{
   unsigned width, height;

   if (s->ring_failures == 0)
      return true;

   apple_glx_iosurface_get_window_size(s->iosurface, &width, &height);
   if (width != s->ring_failed_width || height != s->ring_failed_height)
      return true;

   return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) >= s->ring_retry_at;
}

/* The Changed events of the server carry the size of the window.  The round trip of GetGeometry waits behind the flush
 * of the window backing in the server, so the ring asks only when it has no size: after an event without a size (an
 * older server), after an event that no ring took, and when the server did not take the last ring.
 */
static void
check_size_locked(Display * dpy, struct apple_glx_context *ac, struct apple_glx_drawable *d)
{
   struct apple_glx_iosurface *io = d->types.surface.iosurface;
   bool no_ring = apple_glx_iosurface_get_uid(io) == 0;
   bool ask;
   bool destroyed;
   unsigned int width, height, old_width, old_height;

   /* The window is gone, and GetGeometry would raise an error. */
   d->lock(d);
   destroyed = d->types.surface.pending_destroy;
   d->unlock(d);
   if (destroyed)
      return;

   /* A server that refused the last ring does not get a new request for each swap. */
   if (no_ring && !ring_retry_allowed(&d->types.surface))
      return;

   /* The registry has not answered.  The geometry has not changed, and the round trip would only slow the swap. */
   if (no_ring && apple_glx_iosurface_registration_state(io) == APPLE_GLX_IOSURFACE_REGISTRATION_PENDING)
      return;

   ask = apple_glx_iosurface_take_geometry_wanted(io) || no_ring;

   if (ask) {
      if (!get_window_size(dpy, d->drawable, &width, &height))
         return;
      apple_glx_iosurface_set_window_size(io, width, height);
   }

   apple_glx_iosurface_get_window_size(io, &width, &height);
   apple_glx_iosurface_get_size(io, &old_width, &old_height);

   if (width != old_width || height != old_height || no_ring)
      resize_locked(dpy, ac, d, width, height);
}

void
apple_glx_surface_check_size(Display * dpy, struct apple_glx_context *ac)
{
   struct apple_glx_drawable *d = ac->drawable;

   apple_glx_surface_reap();

   if (d == NULL || d->type != APPLE_GLX_DRAWABLE_SURFACE || d->types.surface.iosurface == NULL)
      return;

   /* The application sets the viewport after it sees the resize, so read the events that are already here. */
   XEventsQueued(dpy, QueuedAfterReading);

   apple_glx_iosurface_lock(d->types.surface.iosurface);
   check_size_locked(dpy, ac, d);
   apple_glx_iosurface_unlock(d->types.surface.iosurface);
}

/* Take a buffer of the ring.  The wait reads the connection without a request, so the Present requests stay in flight.
 * It falls back to XSync when no idle event comes.  It ends after the idle timeout, so that a failed server cannot
 * stop the application.
 */
static int
acquire_buffer(Display * dpy, struct apple_glx_iosurface *io)
{
   uint64_t deadline = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) +
                       (uint64_t) apple_glx_iosurface_idle_timeout_ms(io) * 1000000ull;
   struct pollfd pfd = { .fd = ConnectionNumber(dpy), .events = POLLIN };
   unsigned int busy = 0, quiet = 0;
   int index;

   /* The GPU frees the buffers of a hosted layer, and the server sends no event. */
   if (apple_glx_iosurface_is_hosted(io)) {
      while ((index = apple_glx_iosurface_acquire_wait(io, 10)) < 0) {
         if (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) > deadline) {
            apple_glx_log_error("%s: no buffer came free, reusing a buffer", __func__);
            return apple_glx_iosurface_steal(io);
         }
      }
      return index;
   }

   while ((index = apple_glx_iosurface_acquire(io)) < 0) {
      if (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) > deadline) {
         apple_glx_log_error("%s: no BufferIdle event, reusing a buffer", __func__);
         return apple_glx_iosurface_steal(io);
      }

      XEventsQueued(dpy, QueuedAfterFlush);
      if ((index = apple_glx_iosurface_acquire(io)) >= 0)
         break;

      if (poll(&pfd, 1, 10) > 0)
         busy++;
      else
         quiet++;

      if (busy > 3 || quiet > 5) {
         XSync(dpy, False);
         busy = quiet = 0;
      }
   }

   return index;
}

void
apple_glx_surface_present(Display * dpy, struct apple_glx_context *ac)
{
   struct apple_glx_drawable *d = ac->drawable;
   struct apple_glx_iosurface *io;
   bool destroyed;
   int index;

   apple_glx_surface_reap();

   if (d == NULL || d->type != APPLE_GLX_DRAWABLE_SURFACE || d->types.surface.iosurface == NULL)
      return;

   /* The server sent Destroyed for the window.  A present would only raise an error for the application. */
   d->lock(d);
   destroyed = d->types.surface.pending_destroy;
   d->unlock(d);
   if (destroyed)
      return;

   io = d->types.surface.iosurface;
   apple_glx_iosurface_lock(io);

   if (ac->need_update) {
      apple_glx_iosurface_update(ac->context_obj);
      ac->need_update = false;
   }

   /* A resize that the server did not take leaves no ring to present.  Try again first. */
   if (apple_glx_iosurface_get_uid(io) == 0)
      check_size_locked(dpy, ac, d);

   if (apple_glx_iosurface_get_uid(io) != 0) {
      ring_pace(ac, io);

      index = acquire_buffer(dpy, io);

      if (apple_glx_iosurface_blit(io, ac->context_obj, &ac->iosurface_gl, ac->double_buffered, index) &&
          ring_present_buffer(dpy, ac->screen, d->drawable, io, index)) {
         /* The buffer stays taken until the BufferIdle event. */
         /* A hosted layer frees it when the GPU copy is done. */
      }
      else {
         apple_glx_iosurface_release(io, index);
      }
   }

   /* Send the Present request and read the events of the server, which include the size of the window and the idle
    * buffers.  This sends no request that has a reply.
    */
   XEventsQueued(dpy, QueuedAfterFlush);
   check_size_locked(dpy, ac, d);

   apple_glx_iosurface_unlock(io);
}
