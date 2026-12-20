/*
 Copyright (c) 2008, 2009 Apple Inc.
 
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
#ifndef APPLE_GLX_DRAWABLE_H
#define APPLE_GLX_DRAWABLE_H

/* Must be first for:
 * <rdar://problem/6953344>
 */
#include "apple_glx_context.h"

#include <pthread.h>
#include <stdbool.h>
#include <limits.h>
#include <GL/glx.h>
#define XP_NO_X_HEADERS
#include <Xplugin.h>
#undef XP_NO_X_HEADERS

enum
{
   APPLE_GLX_DRAWABLE_SURFACE = 1,
   APPLE_GLX_DRAWABLE_PBUFFER,
   APPLE_GLX_DRAWABLE_PIXMAP
};

/* The flag for the find routine. */
enum
{
   APPLE_GLX_DRAWABLE_LOCK = 2,
   APPLE_GLX_DRAWABLE_REFERENCE = 4
};

struct apple_glx_context;
struct apple_glx_drawable;
struct apple_glx_iosurface;

struct apple_glx_surface
{
   xp_surface_id surface_id;
   unsigned int uid;
   /* Not NULL when the surface uses the IOSurface transport.  surface_id and key are unused then. */
   struct apple_glx_iosurface *iosurface;
   int screen;
   /* CGS window and surface IDs from the server.  Only the macOS 26 workaround uses them.  See
    * https://gitlab.freedesktop.org/mesa/mesa/-/work_items/16523
    */
   unsigned int key[2];
   bool pending_destroy;
   /* A drawable on the legacy transport has its ring in candidate while the registry answers.  The server did not take
    * the last rings, or the registry did not answer: ring_failures counts them in a row.  The next try comes after
    * ring_retry_at, which moves out by 1 s, 2 s, 4 s up to 30 s with each failure, or at once for a new window size.
    */
   struct apple_glx_iosurface *candidate;
   /* The candidate registers a layer.  The next one registers surfaces after the server refused a layer. */
   bool candidate_hosted, prefer_shared;
   unsigned ring_failures;
   uint64_t ring_retry_at;
   unsigned ring_failed_width, ring_failed_height;
   /* The Destroyed event of the server came for a drawable of the IOSurface transport.  The handler of the event only
    * sets this flag and pending_destroy.  Its display reference goes in apple_glx_surface_reap(), on a thread of the
    * application, because the teardown of the ring waits for the GPU and calls the window server.
    */
   bool destroy_deferred;
};

struct apple_glx_pbuffer
{
   GLXPbuffer xid;              /* our pixmap */
   int width, height;
   GLint fbconfigID;
   CGLPBufferObj buffer_obj;
   unsigned long event_mask;
};

struct apple_glx_pixmap
{
   GLXPixmap xpixmap;
   void *buffer;
   int width, height, pitch, /*bytes per pixel */ bpp;
   size_t size;
   char path[PATH_MAX];
   int fd;
   CGLPixelFormatObj pixel_format_obj;
   CGLContextObj context_obj;
   GLint fbconfigID;
};

struct apple_glx_drawable_callbacks
{
   int type;
     bool(*make_current) (struct apple_glx_context * ac,
                          struct apple_glx_drawable * d);
   void (*destroy) (Display * dpy, struct apple_glx_drawable * d);
};

struct apple_glx_drawable
{
   Display *display;
   int reference_count;
   GLXDrawable drawable;
   int type;                    /* APPLE_GLX_DRAWABLE_* */

   union
   {
      struct apple_glx_pixmap pixmap;
      struct apple_glx_pbuffer pbuffer;
      struct apple_glx_surface surface;
   } types;

   struct apple_glx_drawable_callbacks callbacks;

   /* 
    * This mutex protects the reference count and any other drawable data.
    * It's used to prevent an early release of a drawable.
    */
   pthread_mutex_t mutex;
   void (*lock) (struct apple_glx_drawable * agd);
   void (*unlock) (struct apple_glx_drawable * agd);

   void (*reference) (struct apple_glx_drawable * agd);
   void (*release) (struct apple_glx_drawable * agd);

     bool(*destroy) (struct apple_glx_drawable * agd);

     bool(*is_pbuffer) (struct apple_glx_drawable * agd);

     bool(*is_pixmap) (struct apple_glx_drawable * agd);

/*BEGIN These are used for the mixed mode drawing... */
   int width, height;
   int row_bytes;
   char path[PATH_MAX];
   int fd;                      /* The file descriptor for this drawable's shared memory. */
   void *buffer;                /* The memory for the drawable.  Typically shared memory. */
   size_t buffer_length;
     /*END*/ struct apple_glx_drawable *previous, *next;
};

struct apple_glx_context;

/* May return NULL if not found */
struct apple_glx_drawable *apple_glx_find_drawable(Display * dpy,
                                                   GLXDrawable drawable);

/* Returns true on error and locks the agd result with a reference. */
bool apple_glx_drawable_create(Display * dpy,
                               int screen,
                               GLXDrawable drawable,
                               struct apple_glx_drawable **agd,
                               struct apple_glx_drawable_callbacks
                               *callbacks);

/* Returns true on error */
bool apple_glx_create_drawable(Display * dpy,
                               struct apple_glx_context *ac,
                               GLXDrawable drawable,
                               struct apple_glx_drawable **agd);

void apple_glx_garbage_collect_drawables(Display * dpy);

/* 
 * This returns the total number of drawables. 
 * It's mostly intended for debugging and introspection.
 */
unsigned int apple_glx_get_drawable_count(void);

struct apple_glx_drawable *apple_glx_drawable_find_by_type(GLXDrawable
                                                           drawable, int type,
                                                           int flags);

struct apple_glx_drawable *apple_glx_drawable_find(GLXDrawable drawable,
                                                   int flags);


bool apple_glx_drawable_destroy_by_type(Display * dpy, GLXDrawable drawable,
                                        int type);

struct apple_glx_drawable *apple_glx_drawable_find_by_uid(unsigned int uid,
                                                          int flags);

/* Return a surface drawable whose destroy the handler of a Destroyed event deferred, or NULL.  The drawable is locked
 * and referenced, and the call clears destroy_deferred.
 */
struct apple_glx_drawable *apple_glx_drawable_find_deferred_destroy(void);

/* Surfaces */

/* A drawable starts on the legacy transport, and its ring registers in the background.  When the cookie is ready, the
 * swap switches the drawable to the ring.  The begin call runs before the swap of the legacy surface.  It copies the
 * frame into the ring, so that the window keeps its content.  The commit call runs after the swap.  No call waits for
 * the registry.  The begin call returns true when the commit call must follow.
 */
struct apple_glx_upgrade {
   bool active;
   int index;
   unsigned char cookie[16];
};

struct apple_glx_context;

bool apple_glx_surface_upgrade_begin(Display * dpy, struct apple_glx_context *ac, struct apple_glx_upgrade *up);
void apple_glx_surface_upgrade_commit(Display * dpy, struct apple_glx_context *ac, struct apple_glx_upgrade *up);

bool apple_glx_surface_create(Display * dpy, int screen, GLXDrawable drawable,
                              struct apple_glx_drawable **resultptr);

void apple_glx_surface_destroy(unsigned int uid);

/* Finish the destroys that the handler of a Destroyed event deferred.  Call it from a thread of the application, with
 * no lock of a drawable or a ring and not from an event handler.
 */
void apple_glx_surface_reap(void);

/* IOSurface transport.  The caller holds no lock of the drawables or the contexts, and not the display lock. */

/* Blit the default framebuffer of the current context into the ring and ask the server to show it.  The function
 * also follows a change of the window size.  It does nothing for a surface of the legacy transport.
 */
void apple_glx_surface_present(Display * dpy, struct apple_glx_context *ac);

/* Resize the backing and the ring if the window has a new size.  Call it before the application sets the viewport. */
void apple_glx_surface_check_size(Display * dpy, struct apple_glx_context *ac);

/* The handler of the BufferIdle event. */
void apple_glx_surface_buffer_idle(Display * dpy, unsigned int uid, unsigned int index);

/* Workaround for a macOS 26 regression.  See https://gitlab.freedesktop.org/mesa/mesa/-/work_items/16523
 *
 * SkyLight places the surface at the window bottom after each CGLUpdateContext().  This function moves the surface to
 * its real position and flushes the drawable.  Call it after xp_update_gl_context().  It does nothing on earlier macOS
 * releases.
 */
void apple_glx_surface_fix_position(const struct apple_glx_surface *s, CGLContextObj context_obj);

/* Call xp_update_gl_context(), mask the surface layer with the visible region of the window, and call
 * apple_glx_surface_fix_position().  Set in_handler when the caller holds the display lock: the mask is then set later.
 */
void apple_glx_surface_update_context(const struct apple_glx_surface *s, CGLContextObj context_obj, bool in_handler);

/* Pbuffers */

/* Returns true if an error occurred. */
bool apple_glx_pbuffer_create(Display * dpy, GLXFBConfig config,
                              int width, int height, int *errorcode,
                              GLXPbuffer * pbuf);

/* Returns true if the pbuffer was invalid. */
bool apple_glx_pbuffer_destroy(Display * dpy, GLXPbuffer pbuf);

/* Returns true if the pbuffer was valid and the attribute. */
bool apple_glx_pbuffer_query(GLXDrawable d, int attribute,
                             unsigned int *value);

/* Returns true if the GLXDrawable is a valid GLXPbuffer, and the mask is set. */
bool apple_glx_pbuffer_set_event_mask(GLXDrawable d, unsigned long mask);

/* Returns true if the GLXDrawable is a valid GLXPbuffer, and the *mask is set. */
bool apple_glx_pbuffer_get_event_mask(GLXDrawable d, unsigned long *mask);


/* Pixmaps */

/* mode is a struct glx_config * */
/* Returns true if an error occurred. */
bool apple_glx_pixmap_create(Display * dpy, int screen, Pixmap pixmap,
                             const void *mode);

/* Returns true if an error occurred. */
bool apple_glx_pixmap_destroy(Display * dpy, Pixmap pixmap);

bool apple_glx_pixmap_query(GLXPixmap pixmap, int attribute,
                            unsigned int *value);



#endif
