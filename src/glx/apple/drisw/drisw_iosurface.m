/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>

#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define XP_NO_X_HEADERS
#include <Xplugin.h>
#undef XP_NO_X_HEADERS

#include "appledri.h"
#include "drisw_iosurface.h"
#include "qdri_loader.h"

#import <QuartzDRI/QuartzDRI.h>

/* The wait for the registry.  The agent starts on the first lookup of its Mach service. */
#define REGISTER_TIMEOUT_SECONDS 5

/* The accounting of the buffers and the events of the server are in libQuartzDRI (QDRIRing).  This
 * file keeps what is specific to zink: the ring over the memory that the driver imports, and the requests. */
struct ring {
   struct ring *next;
   Display *dpy;
   int screen;
   Drawable drawable;
   bool loopback;
   bool try_hosted;
   unsigned nbuffers;
   QDRIRing *ring;
};

/* The list of rings, to find the ring of a drawable. */
static pthread_mutex_t rings_lock = PTHREAD_MUTEX_INITIALIZER;
static struct ring *rings;

/* True when the server and this system can host a layer.  Set by drisw_iosurface_probe(). */
static bool layerhost_usable;

/* The client id that the X server knows this process by.  The calls are the ones that libGL makes for AppleGL. */
static xp_client_id
client_id(void)
{
   static xp_client_id id;

   if (0 == id) {
      if ((XP_Success != xp_init(XP_IN_BACKGROUND)) ||
          (Success != xp_get_client_id(&id))) {
         return 0;
      }
   }

   return id;
}

static bool
env_is(const char *name, const char *value)
{
   const char *env = getenv(name);

   return env != NULL && strcmp(env, value) == 0;
}

static bool
env_is_off(const char *name)
{
   return env_is(name, "0") || env_is(name, "false") || env_is(name, "no") || env_is(name, "off");
}

/* The events go to the rings of libQuartzDRI, which find their ring by the display and the uid. */
static void
buffer_idle(Display *dpy, unsigned int uid, unsigned int index)
{
   [NSClassFromString(@"QDRIRing") noteBufferIdleForOwner:dpy uid:uid index:index];
}

static void
size_changed(Display *dpy, unsigned int uid, unsigned int width, unsigned int height)
{
   [NSClassFromString(@"QDRIRing") noteWindowSizeForOwner:dpy uid:uid width:width height:height];
}

static void
display_changed(Display *dpy, unsigned int uid, unsigned int display, unsigned int scale)
{
   [NSClassFromString(@"QDRIRing") noteDisplayForOwner:dpy uid:uid display:display scale:scale];
}

static struct ring *
find_ring_locked(Display *dpy, Drawable drawable)
{
   for (struct ring *r = rings; r != NULL; r = r->next) {
      if (r->dpy == dpy && r->drawable == drawable)
         return r;
   }
   return NULL;
}

bool
drisw_iosurface_window_size(Display *dpy, Drawable drawable, unsigned *width, unsigned *height)
{
   QDRIRing *ring = nil;

   /* Read the events that already arrived, without waiting for a reply. */
   XEventsQueued(dpy, QueuedAfterFlush);

   pthread_mutex_lock(&rings_lock);
   struct ring *r = find_ring_locked(dpy, drawable);

   if (r != NULL && !r->loopback)
      ring = r->ring;
   pthread_mutex_unlock(&rings_lock);

   if (ring == nil || ring.needsGeometry)
      return false;

   *width = (unsigned) ring.windowWidth;
   *height = (unsigned) ring.windowHeight;
   return true;
}

void
drisw_iosurface_set_window_size(Display *dpy, Drawable drawable, unsigned width, unsigned height)
{
   QDRIRing *ring = nil;

   pthread_mutex_lock(&rings_lock);
   struct ring *r = find_ring_locked(dpy, drawable);

   if (r != NULL)
      ring = r->ring;
   pthread_mutex_unlock(&rings_lock);

   [ring setWindowWidth:width height:height];
}

bool
drisw_iosurface_probe(Display *dpy)
{
   static dispatch_once_t once;
   int event_base, error_base, major, minor, patch;
   unsigned int capabilities = 0;

   if (env_is_off("LIBGL_APPLEDRI_IOSURFACE"))
      return false;
   /* The ring is a class of libQuartzDRI.dylib, so loopback needs the library too. */
   if (env_is("LIBGL_APPLEDRI_IOSURFACE", "loopback"))
      return qdri_loader_load();

   if (!XAppleDRIQueryExtension(dpy, &event_base, &error_base) ||
       !XAppleDRIQueryVersion(dpy, &major, &minor, &patch, &capabilities))
      return false;
   if (!(major > 1 || (major == 1 && minor >= 2)) || !(capabilities & APPLE_DRI_CAP_IOSURFACE))
      return false;

   @autoreleasepool {
      if (!qdri_loader_load())
         return false;

      /* LIBGL_APPLEDRI_LAYERHOST=0 keeps the copy of the X server.  =1 logs when the layer is not possible. */
      const char *layerhost = getenv("LIBGL_APPLEDRI_LAYERHOST");
      bool forced = layerhost != NULL && layerhost[0] != '\0' && atoi(layerhost) != 0;

      if (layerhost == NULL || layerhost[0] == '\0' || forced) {
         layerhost_usable = (capabilities & APPLE_DRI_CAP_CALAYERHOST) &&
                            [NSClassFromString(@"QDRILayerHost") supported];
         if (forced && !layerhost_usable)
            fprintf(stderr, "libGL: LIBGL_APPLEDRI_LAYERHOST=1, but the X server or this system cannot host a layer. "
                            "Using the IOSurface copy.\n");
      }
      else {
         layerhost_usable = false;
      }
   }

   dispatch_once(&once, ^{
      XAppleDRISetBufferIdleHandler(buffer_idle);
      XAppleDRISetSurfaceSizeHandler(size_changed);
      XAppleDRISetSurfaceDisplayHandler(display_changed);
   });
   return true;
}

static void
ring_free(struct ring *r)
{
   @autoreleasepool {
      [r->ring invalidate];
   }
   /* The struct is plain C memory.  ARC releases the strong ring only through this assignment. */
   r->ring = nil;
   free(r);
}

/* The ring of a drawable that waits for the registry.  The X requests need the answer, so the call that polls it sends
 * them.  No thread of the library sends a request, and no call waits for the registry while the caller holds a lock of
 * GLX or of Xlib. */
static struct ring *pendings;

static struct ring *
take_pending(Display *dpy, Drawable drawable)
{
   pthread_mutex_lock(&rings_lock);
   for (struct ring **p = &pendings; *p != NULL; p = &(*p)->next) {
      if ((*p)->dpy == dpy && (*p)->drawable == drawable) {
         struct ring *r = *p;

         *p = r->next;
         r->next = NULL;
         pthread_mutex_unlock(&rings_lock);
         return r;
      }
   }
   pthread_mutex_unlock(&rings_lock);
   return NULL;
}

static void
keep_pending(struct ring *r)
{
   pthread_mutex_lock(&rings_lock);
   r->next = pendings;
   pendings = r;
   pthread_mutex_unlock(&rings_lock);
}

/* The drawable is gone.  A registration that is under way ends, and the registry drops its cookie. */
void
drisw_iosurface_drawable_destroy(Display *dpy, Drawable drawable)
{
   struct ring *r = take_pending(dpy, drawable);

   if (r != NULL)
      ring_free(r);
}

/* Fill in the buffers for the driver.  Return false if the memory does not fit what the driver imports. */
static bool
fill_buffers(struct ring *r, unsigned nbuffers, struct dri_shared_buffer *buffers)
{
   const long page_size = sysconf(_SC_PAGESIZE);

   for (unsigned i = 0; i < nbuffers; i++) {
      IOSurfaceRef surface = [r->ring surfaceAtIndex:i];

      buffers[i].map = IOSurfaceGetBaseAddress(surface);
      buffers[i].size = IOSurfaceGetAllocSize(surface);
      buffers[i].stride = (unsigned) IOSurfaceGetBytesPerRow(surface);
      /* The driver imports the memory as host memory, which needs whole pages. */
      if (buffers[i].map == NULL || ((uintptr_t) buffers[i].map % page_size) != 0 ||
          (buffers[i].size % page_size) != 0)
         return false;
   }
   return true;
}

static void
begin_registration(struct ring *r)
{
   [r->ring beginRegistrationHosted:r->try_hosted registry:nil timeout:REGISTER_TIMEOUT_SECONDS];
}

/* Send the request that makes the server show the ring.  Return true on success. */
static bool
send_request(struct ring *r, Display *dpy, int screen, Drawable drawable, unsigned width, unsigned height,
             QDRICookie cookie, unsigned int *uid)
{
   if (r->ring.hosted)
      return XAppleDRICreateHostedSurface(dpy, screen, drawable, client_id(), cookie.bytes, width, height, uid) &&
             *uid != 0;

   return XAppleDRICreateSharedSurface(dpy, screen, drawable, client_id(), cookie.bytes, width, height, r->nbuffers,
                                       QuartzDRISharedSurfaceFormatBGRA8, uid) && *uid != 0;
}

/* Make the ring of a window live: add it to the list that finds a ring by its drawable. */
static void
make_live(struct ring *r)
{
   pthread_mutex_lock(&rings_lock);
   r->next = rings;
   rings = r;
   pthread_mutex_unlock(&rings_lock);
}

enum dri_shared_surface_status
drisw_iosurface_ring_create(Display *dpy, int screen, Drawable drawable, unsigned width, unsigned height,
                            unsigned nbuffers, struct dri_shared_buffer *buffers, void **result)
{
   struct ring *r;

   /* The request fields are 16 bits wide. */
   if (width == 0 || height == 0 || width > 0xffff || height > 0xffff ||
       nbuffers < QuartzDRISharedSurfaceMinBuffers || nbuffers > QuartzDRISharedSurfaceMaxBuffers)
      return DRI_SHARED_SURFACE_FAILED;

   r = take_pending(dpy, drawable);
   if (r != NULL && (r->ring.width != width || r->ring.height != height || r->nbuffers != nbuffers)) {
      /* A resize in the meantime.  The answer of the registry is for surfaces of the old size. */
      ring_free(r);
      r = NULL;
   }

   @autoreleasepool {
      if (r == NULL) {
         Class ring_class = NSClassFromString(@"QDRIRing");

         r = calloc(1, sizeof(*r));
         if (r == NULL)
            return DRI_SHARED_SURFACE_FAILED;
         r->dpy = dpy;
         r->screen = screen;
         r->drawable = drawable;
         r->nbuffers = nbuffers;
         r->loopback = env_is("LIBGL_APPLEDRI_IOSURFACE", "loopback");
         r->try_hosted = layerhost_usable;

         /* The GPU copy writes tightly packed rows, so the pitch must stay at the width of the frame. */
         if (ring_class != Nil)
            r->ring = [[ring_class alloc] initWithOwner:dpy width:width height:height bufferCount:nbuffers
                                          tightlyPacked:YES];
         if (r->ring == nil || !fill_buffers(r, nbuffers, buffers)) {
            ring_free(r);
            return DRI_SHARED_SURFACE_FAILED;
         }

         if (r->loopback) {
            make_live(r);
            *result = r;
            return DRI_SHARED_SURFACE_OK;
         }

         /* The driver copies this frame through the screen.  A later call finds the answer. */
         begin_registration(r);
         keep_pending(r);
         return DRI_SHARED_SURFACE_PENDING;
      }

      switch (r->ring.registrationState) {
      case QDRIRingRegistrationPending:
         keep_pending(r);
         return DRI_SHARED_SURFACE_PENDING;

      case QDRIRingRegistrationReady: {
         QDRICookie cookie;
         unsigned int uid = 0;

         if (![r->ring takeRegistrationCookie:&cookie error:NULL])
            break;

         if (!send_request(r, dpy, screen, drawable, width, height, cookie, &uid)) {
            if (r->ring.hosted) {
               /* A server that does not take the layer gets the copy of the surfaces. */
               [r->ring discardCookie:cookie];
               [r->ring unhostLayer];
               r->try_hosted = false;
               begin_registration(r);
               keep_pending(r);
               return DRI_SHARED_SURFACE_PENDING;
            }
            [r->ring discardCookie:cookie];
            break;
         }

         r->ring.uid = uid;
         /* The first Changed event came before the reply, when no ring had the uid. */
         if (r->ring.hosted) {
            unsigned int display, scale;

            if (XAppleDRIGetSurfaceDisplay(uid, &display, &scale))
               [r->ring noteDisplay:display scale:scale];
         }
         if (!fill_buffers(r, nbuffers, buffers))
            break;
         make_live(r);
         *result = r;
         return DRI_SHARED_SURFACE_OK;
      }

      case QDRIRingRegistrationFailed: {
         NSError *error = nil;

         QDRICookie unused;

         [r->ring takeRegistrationCookie:&unused error:&error];
         if (r->try_hosted) {
            /* The layer did not register.  Try the surfaces. */
            r->try_hosted = false;
            begin_registration(r);
            keep_pending(r);
            return DRI_SHARED_SURFACE_PENDING;
         }
         fprintf(stderr, "libGL: QDRIRegistry registration failed: %s\n", error.localizedDescription.UTF8String);
         break;
      }

      case QDRIRingRegistrationNone:
         break;
      }
   }

   ring_free(r);
   return DRI_SHARED_SURFACE_FAILED;
}

static long
elapsed_ms(const struct timespec *start)
{
   struct timespec now;

   clock_gettime(CLOCK_MONOTONIC, &now);
   return (now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000;
}

unsigned
drisw_iosurface_ring_acquire(void *ptr)
{
   struct ring *r = ptr;
   struct timespec start;
   bool hosted = r->ring.hosted;
   /* A server that does not answer must not hang the application.  The ring measures how long the server needs. */
   long timeout_ms = (long) (r->ring.idleTimeout * 1000);

   clock_gettime(CLOCK_MONOTONIC, &start);
   for (;;) {
      /* The GPU frees the buffers of a hosted ring, and the server sends no event. */
      NSInteger index = hosted ? [r->ring acquireBufferWithTimeout:0.005] : [r->ring acquireBuffer];

      if (index >= 0)
         return (unsigned) index;

      if (elapsed_ms(&start) > timeout_ms) {
         /* Take the oldest buffer.  The window can tear, and the application keeps running. */
         static bool warned;

         if (!warned) {
            fprintf(stderr, "libGL: the X server did not return a shared surface buffer in %ld ms\n", timeout_ms);
            warned = true;
         }
         return (unsigned) [r->ring stealBuffer];
      }

      if (hosted)
         continue;

      /* The idle event arrives in the event stream.  Read it, and let the handler clear the flag. */
      struct pollfd pfd = {.fd = ConnectionNumber(r->dpy), .events = POLLIN};
      poll(&pfd, 1, 5);
      XEventsQueued(r->dpy, QueuedAfterReading);
   }
}

static void
dump_frame(const struct ring *r, unsigned index)
{
   const char *path = getenv("LIBGL_APPLEDRI_IOSURFACE_DUMP");
   char tmp[PATH_MAX];
   FILE *f;

   if (path == NULL || snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int) sizeof(tmp) ||
       (f = fopen(tmp, "wb")) == NULL)
      return;
   IOSurfaceRef surface = [r->ring surfaceAtIndex:index];
   const unsigned char *base = IOSurfaceGetBaseAddress(surface);
   size_t stride = IOSurfaceGetBytesPerRow(surface);
   unsigned width = (unsigned) r->ring.width, height = (unsigned) r->ring.height;

   fprintf(f, "%u %u\n", width, height);
   for (unsigned y = 0; y < height; y++)
      fwrite(base + y * stride, 4, width, f);
   /* A reader never sees half a frame. */
   if (fclose(f) == 0)
      rename(tmp, path);
}

void
drisw_iosurface_ring_present(void *ptr, unsigned index, unsigned x, unsigned y, unsigned width, unsigned height)
{
   struct ring *r = ptr;
   unsigned ring_width = (unsigned) r->ring.width, ring_height = (unsigned) r->ring.height;

   if (r->loopback) {
      dump_frame(r, index);
      [r->ring releaseBuffer:index];
      return;
   }

   if (r->ring.hosted) {
      /* The buffer is ready, because the driver waited for its copy.  The server needs no request: it shows the layer.
       * The window server composites the whole layer, so the damage does not matter.  The buffer is free again when the
       * GPU has copied it. */
      [r->ring presentHostedBuffer:index];
      return;
   }

   /* The server needs damage inside the surface with an area, or all zero for the whole surface. */
   if (width != 0 || height != 0) {
      if (x >= ring_width || y >= ring_height || width == 0 || height == 0) {
         [r->ring releaseBuffer:index];
         return;
      }
      if (width > ring_width - x)
         width = ring_width - x;
      if (height > ring_height - y)
         height = ring_height - y;
      if (x == 0 && y == 0 && width == ring_width && height == ring_height)
         x = y = width = height = 0;
   }

   if (!XAppleDRIPresentSharedSurface(r->dpy, r->screen, r->drawable, index, 0, x, y, width, height)) {
      /* The server sends no idle event for a request that it did not get. */
      [r->ring releaseBuffer:index];
   }
   XFlush(r->dpy);
}

void
drisw_iosurface_ring_destroy(void *ptr)
{
   struct ring *r = ptr;

   /* The server drops its surface when the window goes, or when the next ring of the window replaces it. */
   pthread_mutex_lock(&rings_lock);
   for (struct ring **p = &rings; *p != NULL; p = &(*p)->next) {
      if (*p == r) {
         *p = r->next;
         break;
      }
   }
   pthread_mutex_unlock(&rings_lock);

   /* The handlers of the presents in flight hold the ring, so its surfaces stay until the GPU is done with them. */
   ring_free(r);
}
