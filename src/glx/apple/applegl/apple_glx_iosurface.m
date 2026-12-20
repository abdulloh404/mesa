/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <CoreGraphics/CoreGraphics.h>

#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <GL/gl.h>
#include <GL/glext.h>

#import <QuartzDRI/QuartzDRI.h>

#include "apple_glx_iosurface.h"
#include "apple_glx_log.h"
#include "qdri_loader.h"

#ifndef GL_TEXTURE_RECTANGLE
#define GL_TEXTURE_RECTANGLE 0x84F5
#endif
#ifndef GL_TEXTURE_BINDING_RECTANGLE
#define GL_TEXTURE_BINDING_RECTANGLE 0x84F6
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#define GL_RENDERBUFFER_BINDING 0x8CA7
#endif
#ifndef GL_RGBA8
#define GL_RGBA8 0x8058
#endif
#ifndef GL_SAMPLES
#define GL_SAMPLES 0x80A9
#endif

#define NBUFFERS APPLE_GLX_IOSURFACE_NBUFFERS

/* CoreGraphics does not declare these functions.  They make the window and the surface that back the default
 * framebuffer.  The window keeps its region and never goes on screen.
 */
extern CGError CGSNewRegionWithRect(const CGRect *rect, void **region);
extern CGError CGSReleaseRegion(void *region);
extern CGError CGSNewWindow(uint32_t cid, int backing_type, float x, float y, void *region, uint32_t *wid);
extern CGError CGSReleaseWindow(uint32_t cid, uint32_t wid);
extern CGError CGSSetWindowAlpha(uint32_t cid, uint32_t wid, float alpha);
extern CGError CGSAddSurface(uint32_t cid, uint32_t wid, uint32_t *sid);
extern CGError CGSRemoveSurface(uint32_t cid, uint32_t wid, uint32_t sid);
extern CGError CGSSetSurfaceBounds(uint32_t cid, uint32_t wid, uint32_t sid, CGRect bounds);
extern CGError CGSOrderSurface(uint32_t cid, uint32_t wid, uint32_t sid, int order, int relative);

#define CGS_BACKING_BUFFERED 2
#define CGS_ORDER_ABOVE 1

struct gl_api {
   bool loaded;
   void (*GenTextures)(GLsizei n, GLuint *textures);
   void (*DeleteTextures)(GLsizei n, const GLuint *textures);
   void (*BindTexture)(GLenum target, GLuint texture);
   void (*GenFramebuffers)(GLsizei n, GLuint *ids);
   void (*DeleteFramebuffers)(GLsizei n, const GLuint *ids);
   void (*BindFramebuffer)(GLenum target, GLuint framebuffer);
   void (*FramebufferTexture2D)(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
   GLenum (*CheckFramebufferStatus)(GLenum target);
   void (*GenRenderbuffers)(GLsizei n, GLuint *ids);
   void (*DeleteRenderbuffers)(GLsizei n, const GLuint *ids);
   void (*BindRenderbuffer)(GLenum target, GLuint renderbuffer);
   void (*RenderbufferStorage)(GLenum target, GLenum internal_format, GLsizei width, GLsizei height);
   void (*FramebufferRenderbuffer)(GLenum target, GLenum attachment, GLenum rb_target, GLuint renderbuffer);
   GLenum (*GetError)(void);
   void (*BlitFramebuffer)(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1,
                           GLbitfield mask, GLenum filter);
   void (*GetIntegerv)(GLenum pname, GLint *params);
   GLboolean (*IsEnabled)(GLenum cap);
   void (*Enable)(GLenum cap);
   void (*Disable)(GLenum cap);
   void (*ReadBuffer)(GLenum mode);
   void (*Finish)(void);
   CGLError (*TexImageIOSurface2D)(CGLContextObj ctx, GLenum target, GLenum internal_format, GLsizei width,
                                   GLsizei height, GLenum format, GLenum type, IOSurfaceRef surface, GLuint plane);
   CGLError (*SetSurface)(CGLContextObj ctx, uint32_t cid, uint32_t wid, uint32_t sid);
   CGLError (*UpdateContext)(CGLContextObj ctx);
};

static struct gl_api gl;

/* The accounting of the ring and the registration are in libQuartzDRI (QDRIRing).  This file keeps what is
 * specific to CGL: the private window that backs the default framebuffer, and the blit into the ring.  The wait for the
 * registry has this limit. */
#define REGISTER_TIMEOUT_SECONDS 10

struct apple_glx_iosurface {
   /* The backing of the default framebuffer.  It never changes except by resize. */
   uint32_t cid, wid, sid;

   /* The surfaces, the buffer state and the events of the server. */
   QDRIRing *ring;

   /* swap_lock lets one thread at a time swap or resize. */
   pthread_mutex_t swap_lock;
   uint64_t last_present;       /* time slot of the last present, clock_gettime_nsec_np, 0 for none */
};

struct apple_glx_iosurface_gl {
   const struct apple_glx_iosurface *io;
   uint64_t generation;
   GLuint textures[NBUFFERS];
   GLuint fbo;
   /* A single-sample copy of the default framebuffer, for a multisampled visual.  Only a blit with equal rectangles
    * resolves samples, and the flip of the rows needs different ones.
    */
   GLuint resolve_fbo, resolve_rb;
};

#define LOAD(handle, field, name) \
   do { \
      *(void **) &gl.field = dlsym(handle, name); \
      if (gl.field == NULL) { \
         apple_glx_log_error("%s: %s is missing", __func__, name); \
         ok = false; \
      } \
   } while (0)

bool
apple_glx_iosurface_load(void *handle)
{
   bool ok = true;

   if (gl.loaded)
      return true;

   LOAD(handle, GenTextures, "glGenTextures");
   LOAD(handle, DeleteTextures, "glDeleteTextures");
   LOAD(handle, BindTexture, "glBindTexture");
   LOAD(handle, GenFramebuffers, "glGenFramebuffers");
   LOAD(handle, DeleteFramebuffers, "glDeleteFramebuffers");
   LOAD(handle, BindFramebuffer, "glBindFramebuffer");
   LOAD(handle, FramebufferTexture2D, "glFramebufferTexture2D");
   LOAD(handle, CheckFramebufferStatus, "glCheckFramebufferStatus");
   LOAD(handle, GenRenderbuffers, "glGenRenderbuffers");
   LOAD(handle, DeleteRenderbuffers, "glDeleteRenderbuffers");
   LOAD(handle, BindRenderbuffer, "glBindRenderbuffer");
   LOAD(handle, RenderbufferStorage, "glRenderbufferStorage");
   LOAD(handle, FramebufferRenderbuffer, "glFramebufferRenderbuffer");
   LOAD(handle, GetError, "glGetError");
   LOAD(handle, BlitFramebuffer, "glBlitFramebuffer");
   LOAD(handle, GetIntegerv, "glGetIntegerv");
   LOAD(handle, IsEnabled, "glIsEnabled");
   LOAD(handle, Enable, "glEnable");
   LOAD(handle, Disable, "glDisable");
   LOAD(handle, ReadBuffer, "glReadBuffer");
   LOAD(handle, Finish, "glFinish");
   LOAD(handle, TexImageIOSurface2D, "CGLTexImageIOSurface2D");
   LOAD(handle, SetSurface, "CGLSetSurface");
   LOAD(handle, UpdateContext, "CGLUpdateContext");

   gl.loaded = ok;
   return ok;
}

/* The registry client */

static QDRIRegistry *registry_override;

void
apple_glx_iosurface_set_registry(void *r)
{
   id old = registry_override;

   registry_override = [(id) r retain];
   [old release];
}

/* Return the registry client for the calls of the ring, or nil to let the ring use the shared one. */
static QDRIRegistry *
registry_for_ring(void)
{
   return registry_override;
}

/* libQuartzDRI.dylib is a weak dependency: a libGL without the library still runs with the legacy path. */
bool
apple_glx_iosurface_registry_available(void)
{
   return qdri_loader_load();
}

static void
log_error(const char *what, NSError *error)
{
   apple_glx_log_error("%s: %{public}s", what, error.description.UTF8String);
}

void
apple_glx_iosurface_begin_registration(struct apple_glx_iosurface *io)
{
   @autoreleasepool {
      [io->ring beginRegistrationHosted:NO registry:registry_for_ring() timeout:REGISTER_TIMEOUT_SECONDS];
   }
}

void
apple_glx_iosurface_begin_hosted_registration(struct apple_glx_iosurface *io)
{
   @autoreleasepool {
      [io->ring beginRegistrationHosted:YES registry:registry_for_ring() timeout:REGISTER_TIMEOUT_SECONDS];
   }
}

enum apple_glx_iosurface_registration
apple_glx_iosurface_registration_state(struct apple_glx_iosurface *io)
{
   switch (io->ring.registrationState) {
   case QDRIRingRegistrationPending:
      return APPLE_GLX_IOSURFACE_REGISTRATION_PENDING;
   case QDRIRingRegistrationReady:
      return APPLE_GLX_IOSURFACE_REGISTRATION_READY;
   case QDRIRingRegistrationFailed:
      return APPLE_GLX_IOSURFACE_REGISTRATION_FAILED;
   default:
      return APPLE_GLX_IOSURFACE_REGISTRATION_NONE;
   }
}

bool
apple_glx_iosurface_take_cookie(struct apple_glx_iosurface *io, unsigned char cookie[APPLE_GLX_IOSURFACE_COOKIE_SIZE])
{
   QDRICookie c;
   NSError *error = nil;
   bool ok;

   @autoreleasepool {
      ok = [io->ring takeRegistrationCookie:&c error:&error];
      /* The error belongs to the pool.  This file does not use ARC, so log it before the pool drains. */
      if (!ok && error != nil)
         log_error("registration failed", error);
   }
   if (!ok)
      return false;
   memcpy(cookie, c.bytes, sizeof(c.bytes));
   return true;
}

void
apple_glx_iosurface_discard_cookie(struct apple_glx_iosurface *io,
                                   const unsigned char cookie[APPLE_GLX_IOSURFACE_COOKIE_SIZE])
{
   @autoreleasepool {
      [io->ring discardCookie:QDRICookieMake(cookie)];
   }
}

/* Hosted layer */

bool
apple_glx_iosurface_layer_available(void)
{
   Class cls;
   bool ok;

   if (!qdri_loader_load() || (cls = NSClassFromString(@"QDRILayerHost")) == Nil)
      return false;

   @autoreleasepool {
      ok = [cls supported];
   }

   return ok;
}

void
apple_glx_iosurface_unhost_layer(struct apple_glx_iosurface *io)
{
   @autoreleasepool {
      [io->ring unhostLayer];
   }
}

bool
apple_glx_iosurface_is_hosted(const struct apple_glx_iosurface *io)
{
   return io->ring.hosted;
}

bool
apple_glx_iosurface_present_hosted(struct apple_glx_iosurface *io, int index)
{
   return [io->ring presentHostedBuffer:(NSUInteger) index];
}

/* Ring and backing */

struct apple_glx_iosurface *
apple_glx_iosurface_create(const void *owner, uint32_t cid, unsigned width, unsigned height)
{
   struct apple_glx_iosurface *io;
   CGRect rect = CGRectMake(0, 0, width, height);
   void *region = NULL;
   Class ring_class;

   if (!gl.loaded || width == 0 || height == 0 || !qdri_loader_load() ||
       (ring_class = NSClassFromString(@"QDRIRing")) == Nil)
      return NULL;

   io = calloc(1, sizeof *io);
   if (io == NULL)
      return NULL;

   io->cid = cid;
   @autoreleasepool {
      io->ring = [[ring_class alloc] initWithOwner:owner width:width height:height bufferCount:NBUFFERS
                                     tightlyPacked:NO];
   }
   if (io->ring == nil) {
      free(io);
      return NULL;
   }

   /* The window never goes on screen, so no compositor reads the surface.  Its place and size do not matter. */
   if (CGSNewRegionWithRect(&rect, &region) != kCGErrorSuccess ||
       CGSNewWindow(cid, CGS_BACKING_BUFFERED, -20000, -20000, region, &io->wid) != kCGErrorSuccess) {
      apple_glx_log_error("%s: cannot create the backing window", __func__);
      goto fail_window;
   }
   CGSReleaseRegion(region);
   CGSSetWindowAlpha(cid, io->wid, 0);

   if (CGSAddSurface(cid, io->wid, &io->sid) != kCGErrorSuccess ||
       CGSSetSurfaceBounds(cid, io->wid, io->sid, rect) != kCGErrorSuccess ||
       CGSOrderSurface(cid, io->wid, io->sid, CGS_ORDER_ABOVE, 0) != kCGErrorSuccess) {
      apple_glx_log_error("%s: cannot create the backing surface", __func__);
      CGSReleaseWindow(cid, io->wid);
      goto fail;
   }

   pthread_mutex_init(&io->swap_lock, NULL);
   return io;

fail_window:
   if (region != NULL)
      CGSReleaseRegion(region);
fail:
   @autoreleasepool {
      [io->ring invalidate];
   }
   [io->ring release];
   free(io);
   return NULL;
}

void
apple_glx_iosurface_destroy(struct apple_glx_iosurface *io)
{
   if (io == NULL)
      return;

   /* The ring takes no more events.  The handlers of the presents in flight hold the ring, so it ends after the last
    * one.  The ring is not used from this struct again. */
   @autoreleasepool {
      [io->ring invalidate];
   }
   [io->ring release];

   CGSRemoveSurface(io->cid, io->wid, io->sid);
   CGSReleaseWindow(io->cid, io->wid);

   pthread_mutex_destroy(&io->swap_lock);
   free(io);
}

bool
apple_glx_iosurface_attach(struct apple_glx_iosurface *io, CGLContextObj ctx)
{
   CGLError error = gl.SetSurface(ctx, io->cid, io->wid, io->sid);

   if (error != kCGLNoError) {
      apple_glx_log_error("%s: CGLSetSurface failed: %d", __func__, error);
      return false;
   }

   gl.UpdateContext(ctx);
   return true;
}

void
apple_glx_iosurface_update(CGLContextObj ctx)
{
   gl.UpdateContext(ctx);
}

bool
apple_glx_iosurface_resize(struct apple_glx_iosurface *io, unsigned width, unsigned height)
{
   CGRect rect = CGRectMake(0, 0, width, height);
   unsigned old_width = (unsigned) io->ring.width, old_height = (unsigned) io->ring.height;

   if (width == 0 || height == 0 || CGSSetSurfaceBounds(io->cid, io->wid, io->sid, rect) != kCGErrorSuccess)
      return false;

   /* The old ring stays valid until the new surfaces exist. */
   BOOL resized;
   @autoreleasepool {
      resized = [io->ring resizeSurfacesToWidth:width height:height];
   }
   if (!resized) {
      CGSSetSurfaceBounds(io->cid, io->wid, io->sid, CGRectMake(0, 0, old_width, old_height));
      return false;
   }

   return true;
}

void
apple_glx_iosurface_get_size(const struct apple_glx_iosurface *io, unsigned *width, unsigned *height)
{
   *width = (unsigned) io->ring.width;
   *height = (unsigned) io->ring.height;
}

void
apple_glx_iosurface_set_uid(struct apple_glx_iosurface *io, unsigned int uid)
{
   io->ring.uid = uid;
}

unsigned int
apple_glx_iosurface_get_uid(struct apple_glx_iosurface *io)
{
   return io->ring.uid;
}

/* The events of the server.  The ring finds its events by the owner and the uid. */

bool
apple_glx_iosurface_note_size(const void *owner, unsigned int uid, unsigned width, unsigned height)
{
   return [NSClassFromString(@"QDRIRing") noteWindowSizeForOwner:owner uid:uid width:width height:height];
}

void
apple_glx_iosurface_note_display(const void *owner, unsigned int uid, unsigned int display, unsigned int scale)
{
   [NSClassFromString(@"QDRIRing") noteDisplayForOwner:owner uid:uid display:display scale:scale];
}

void
apple_glx_iosurface_set_display(struct apple_glx_iosurface *io, unsigned int display, unsigned int scale)
{
   [io->ring noteDisplay:display scale:scale];
}

void
apple_glx_iosurface_buffer_idle(const void *owner, unsigned int uid, unsigned int index)
{
   [NSClassFromString(@"QDRIRing") noteBufferIdleForOwner:owner uid:uid index:index];
}

bool
apple_glx_iosurface_take_geometry_wanted(struct apple_glx_iosurface *io)
{
   return [io->ring takeGeometryWanted];
}

void
apple_glx_iosurface_set_window_size(struct apple_glx_iosurface *io, unsigned width, unsigned height)
{
   [io->ring setWindowWidth:width height:height];
}

void
apple_glx_iosurface_get_window_size(struct apple_glx_iosurface *io, unsigned *width, unsigned *height)
{
   *width = (unsigned) io->ring.windowWidth;
   *height = (unsigned) io->ring.windowHeight;
}

uint64_t
apple_glx_iosurface_get_events(struct apple_glx_iosurface *io)
{
   return io->ring.eventCount;
}

void
apple_glx_iosurface_lock(struct apple_glx_iosurface *io)
{
   pthread_mutex_lock(&io->swap_lock);
}

void
apple_glx_iosurface_unlock(struct apple_glx_iosurface *io)
{
   pthread_mutex_unlock(&io->swap_lock);
}

/* Buffer ownership */

int
apple_glx_iosurface_acquire(struct apple_glx_iosurface *io)
{
   return (int) [io->ring acquireBuffer];
}

unsigned
apple_glx_iosurface_idle_timeout_ms(struct apple_glx_iosurface *io)
{
   return (unsigned) (io->ring.idleTimeout * 1000);
}

int
apple_glx_iosurface_steal(struct apple_glx_iosurface *io)
{
   return (int) [io->ring stealBuffer];
}

void
apple_glx_iosurface_release(struct apple_glx_iosurface *io, int index)
{
   [io->ring releaseBuffer:(NSUInteger) index];
}

int
apple_glx_iosurface_acquire_wait(struct apple_glx_iosurface *io, unsigned timeout_ms)
{
   return (int) [io->ring acquireBufferWithTimeout:timeout_ms / 1000.0];
}

/* GL */

static void
gl_state_delete_objects(struct apple_glx_iosurface_gl *state)
{
   if (state->fbo != 0) {
      gl.DeleteFramebuffers(1, &state->fbo);
      state->fbo = 0;
   }
   if (state->textures[0] != 0) {
      gl.DeleteTextures(NBUFFERS, state->textures);
      memset(state->textures, 0, sizeof state->textures);
   }
   if (state->resolve_fbo != 0) {
      gl.DeleteFramebuffers(1, &state->resolve_fbo);
      state->resolve_fbo = 0;
   }
   if (state->resolve_rb != 0) {
      gl.DeleteRenderbuffers(1, &state->resolve_rb);
      state->resolve_rb = 0;
   }
}

/* Make the single-sample framebuffer that takes the resolve of a multisampled default framebuffer.  Leave the binding
 * of the renderbuffer and of the framebuffers as they were.
 */
static bool
gl_state_setup_resolve(struct apple_glx_iosurface *io, struct apple_glx_iosurface_gl *state)
{
   GLint saved_renderbuffer = 0;
   GLenum status;

   gl.GetIntegerv(GL_RENDERBUFFER_BINDING, &saved_renderbuffer);
   gl.GenRenderbuffers(1, &state->resolve_rb);
   gl.BindRenderbuffer(GL_RENDERBUFFER, state->resolve_rb);
   gl.RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, (GLsizei) io->ring.width, (GLsizei) io->ring.height);
   gl.BindRenderbuffer(GL_RENDERBUFFER, (GLuint) saved_renderbuffer);

   gl.GenFramebuffers(1, &state->resolve_fbo);
   gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, state->resolve_fbo);
   gl.FramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, state->resolve_rb);
   status = gl.CheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);

   return status == GL_FRAMEBUFFER_COMPLETE;
}

void
apple_glx_iosurface_gl_free(struct apple_glx_iosurface_gl *state, bool context_is_current)
{
   if (state == NULL)
      return;

   if (context_is_current)
      gl_state_delete_objects(state);

   free(state);
}

/* Make the textures of the ring and the framebuffer in the current context.  This leaves the binding of the texture
 * unit of the application as it was.
 */
static bool
gl_state_setup(struct apple_glx_iosurface *io, CGLContextObj ctx, struct apple_glx_iosurface_gl *state)
{
   GLint saved_texture = 0;
   bool ok = true;

   gl_state_delete_objects(state);

   gl.GenTextures(NBUFFERS, state->textures);
   gl.GenFramebuffers(1, &state->fbo);

   gl.GetIntegerv(GL_TEXTURE_BINDING_RECTANGLE, &saved_texture);
   for (int i = 0; i < NBUFFERS && ok; i++) {
      gl.BindTexture(GL_TEXTURE_RECTANGLE, state->textures[i]);
      /* BGRA with 8 bits for each channel is the only format that CGL accepts for an IOSurface. */
      if (gl.TexImageIOSurface2D(ctx, GL_TEXTURE_RECTANGLE, GL_RGBA, (GLsizei) io->ring.width,
                                 (GLsizei) io->ring.height, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV,
                                 [io->ring surfaceAtIndex:i], 0) != kCGLNoError) {
         apple_glx_log_error("%s: CGLTexImageIOSurface2D failed", __func__);
         ok = false;
      }
   }
   gl.BindTexture(GL_TEXTURE_RECTANGLE, (GLuint) saved_texture);

   state->io = io;
   state->generation = io->ring.generation;

   return ok;
}

bool
apple_glx_iosurface_blit(struct apple_glx_iosurface *io, CGLContextObj ctx, struct apple_glx_iosurface_gl **pstate,
                         bool double_buffered, int index)
{
   struct apple_glx_iosurface_gl *state = *pstate;
   GLint draw_binding = 0, read_binding = 0, read_buffer = 0;
   GLboolean scissor;
   GLenum status;
   GLint samples = 0;
   GLuint source_fbo = 0;
   GLint w = (GLint) io->ring.width, h = (GLint) io->ring.height;

   if (state == NULL) {
      state = calloc(1, sizeof *state);
      if (state == NULL)
         return false;
      *pstate = state;
   }

   if (state->io != io || state->generation != io->ring.generation || state->fbo == 0) {
      if (!gl_state_setup(io, ctx, state)) {
         gl_state_delete_objects(state);
         state->io = NULL;
         return false;
      }
   }

   gl.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw_binding);
   gl.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read_binding);
   scissor = gl.IsEnabled(GL_SCISSOR_TEST);

   /* The source is the default framebuffer, as the application left it. */
   gl.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
   gl.GetIntegerv(GL_READ_BUFFER, &read_buffer);
   gl.ReadBuffer(double_buffered ? GL_BACK : GL_FRONT);

   /* A blit cannot resolve samples and flip the rows in one step: GL_INVALID_OPERATION.  A multisampled source goes
    * through a single-sample framebuffer first.
    */
   gl.GetIntegerv(GL_SAMPLES, &samples);
   if (samples > 1) {
      if (state->resolve_fbo == 0 && !gl_state_setup_resolve(io, state)) {
         gl_state_delete_objects(state);
         state->io = NULL;
         gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint) draw_binding);
         gl.BindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint) read_binding);
         return false;
      }
      gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, state->resolve_fbo);
      if (scissor)
         gl.Disable(GL_SCISSOR_TEST);
      gl.BlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
      if (scissor)
         gl.Enable(GL_SCISSOR_TEST);
      source_fbo = state->resolve_fbo;
   }

   gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, state->fbo);
   gl.FramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_RECTANGLE,
                           state->textures[index], 0);
   status = gl.CheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);

   if (status == GL_FRAMEBUFFER_COMPLETE) {
      /* The scissor test applies to a blit.  The memory of an IOSurface has its top row first and GL has the bottom
       * row first, so the blit flips the rows.
       */
      gl.BindFramebuffer(GL_READ_FRAMEBUFFER, source_fbo);
      if (scissor)
         gl.Disable(GL_SCISSOR_TEST);
      gl.BlitFramebuffer(0, 0, w, h, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
      if (scissor)
         gl.Enable(GL_SCISSOR_TEST);
   }
   else {
      apple_glx_log_error("%s: framebuffer status 0x%x", __func__, status);
   }

   gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint) draw_binding);
   gl.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
   gl.ReadBuffer((GLenum) read_buffer);
   gl.BindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint) read_binding);

   /* The application must not see an error of the blit.  A refused blit is a failed frame. */
   for (GLenum error = gl.GetError(); error != GL_NO_ERROR; error = gl.GetError()) {
      apple_glx_log_error("%s: GL error 0x%x", __func__, error);
      status = GL_INVALID_OPERATION;
   }

   /* The server reads the IOSurface on the CPU, and the GPU work must be done before that. */
   gl.Finish();

   return status == GL_FRAMEBUFFER_COMPLETE;
}

/* Pacing.  CGL paces by the swap of the drawable, and there is no swap here. */

/* The highest refresh rate of the active displays, or 0 if none reports one. */
static double
max_display_refresh_rate(void)
{
   CGDirectDisplayID displays[16];
   uint32_t count = 0;
   double best = 0;

   if (CGGetActiveDisplayList(16, displays, &count) != kCGErrorSuccess)
      return 0;

   for (uint32_t i = 0; i < count; i++) {
      CGDisplayModeRef mode = CGDisplayCopyDisplayMode(displays[i]);
      double rate = mode != NULL ? CGDisplayModeGetRefreshRate(mode) : 0;

      if (mode != NULL)
         CGDisplayModeRelease(mode);
      if (rate > best)
         best = rate;
   }

   return best;
}

/* The period of one swap in nanoseconds, or 0 for no pacing.  The default is the fastest active display, so that a
 * window on a faster display than the main one is not held to the slower rate.  LIBGL_APPLEDRI_IOSURFACE_REFRESH
 * selects "max", "main", "off", or a rate in Hz.
 */
static uint64_t
refresh_period_ns(void)
{
   static uint64_t period;
   static dispatch_once_t once;

   /* dispatch_once makes the cache safe for contexts on different threads.  The rate is read once, so a display
    * change later in the process does not change the pacing.
    */
   dispatch_once(&once, ^{
      const char *env = getenv("LIBGL_APPLEDRI_IOSURFACE_REFRESH");
      double rate = 0;

      if (env != NULL && (strcmp(env, "off") == 0 || strcmp(env, "0") == 0)) {
         rate = -1;
      }
      else if (env != NULL && strcmp(env, "main") == 0) {
         CGDisplayModeRef mode = CGDisplayCopyDisplayMode(CGMainDisplayID());

         rate = mode != NULL ? CGDisplayModeGetRefreshRate(mode) : 0;
         if (mode != NULL)
            CGDisplayModeRelease(mode);
      }
      else if (env != NULL && atof(env) > 0) {
         rate = atof(env);
      }
      else {
         rate = max_display_refresh_rate();
      }

      if (rate == 0)
         rate = 60;
      period = rate > 0 ? (uint64_t) (1e9 / rate) : 0;
   });

   return period;
}

void
apple_glx_iosurface_throttle(struct apple_glx_iosurface *io, int interval)
{
   uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
   uint64_t slot = now;

   if (interval > 0 && io->last_present != 0 && refresh_period_ns() != 0) {
      uint64_t period = (uint64_t) interval * refresh_period_ns();

      /* Count from the previous slot, not from the previous call, so that the time the frame takes does not add to
       * the period.  A frame that is a whole period late starts a new schedule.
       */
      slot = io->last_present + period;

      if (slot > now) {
         struct timespec ts = { .tv_sec = (time_t) ((slot - now) / 1000000000ull),
                                .tv_nsec = (long) ((slot - now) % 1000000000ull) };

         nanosleep(&ts, NULL);
      }
      else if (now - slot >= period) {
         slot = now;
      }
   }

   io->last_present = slot;
}
