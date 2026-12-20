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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdarg.h>
#include <dlfcn.h>
#include <pthread.h>
#include <inttypes.h>
#include "appledri.h"
#include "apple_glx.h"
#include "apple_glx_context.h"
#include "apple_glx_surface_mask.h"
#include "apple_cgl.h"
#include "apple_glx_drawable.h"
#include "apple_glx_iosurface.h"

static bool initialized = false;
static int dri_event_base = 0;

int
apple_get_dri_event_base(void)
{
   if (!initialized) {
      fprintf(stderr,
              "error: dri_event_base called before apple_init_glx!\n");
      abort();
   }
   return dri_event_base;
}

static void
surface_notify_handler(Display * dpy, unsigned int uid, int kind)
{

   switch (kind) {
   case AppleDRISurfaceNotifyDestroyed:
      apple_glx_log_debug("%s: surface destroyed %u", __func__, uid);
      apple_glx_surface_mask_forget(uid);
      apple_glx_surface_destroy(uid);
      break;

   case AppleDRISurfaceNotifyChanged:{
         int updated;

         updated = apple_glx_context_surface_changed(uid, pthread_self());

         apple_glx_log_debug("surface notify updated %d", updated);
      }
      break;

   default:
      fprintf(stderr, "unhandled kind of event: %d in %s\n", kind, __func__);
   }
}

/* The size comes with each Changed event of the server, so the IOSurface transport asks for no geometry. */
static void
surface_size_handler(Display * dpy, unsigned int uid, unsigned int width, unsigned int height)
{
   apple_glx_iosurface_note_size(dpy, uid, width, height);
}

static void
surface_display_handler(Display * dpy, unsigned int uid, unsigned int display, unsigned int scale)
{
   apple_glx_iosurface_note_display(dpy, uid, display, scale);
}

static bool os_workarounds_enabled;

static void
os_workarounds_init(void)
{
   os_workarounds_enabled = getenv("APPLEGL_DISABLE_OS_WORKAROUNDS") == NULL;
}

/* The workarounds for OS bugs have no upper OS version bound.  Setting APPLEGL_DISABLE_OS_WORKAROUNDS in the
 * environment turns them off.  This lets us test and validate newer OS versions without the workarounds.
 */
bool
apple_glx_os_workarounds_enabled(void)
{
   static pthread_once_t once = PTHREAD_ONCE_INIT;

   pthread_once(&once, os_workarounds_init);

   return os_workarounds_enabled;
}

/* The server capabilities.  This should be per display, like dri_event_base. */
static unsigned int server_capabilities;

/* LIBGL_APPLEDRI_IOSURFACE=0 selects the legacy transport (CGS surfaces of the server), and a nonzero number selects
 * the IOSurface transport.  Without the variable the client uses the IOSurface transport whenever the server has
 * APPLE_DRI_CAP_IOSURFACE and the registry is reachable.
 */
static int iosurface_override = -1;

static void
iosurface_policy_init(void)
{
   const char *value = getenv("LIBGL_APPLEDRI_IOSURFACE");

   if (value != NULL && value[0] != '\0')
      iosurface_override = atoi(value) != 0;
}

bool
apple_glx_iosurface_enabled(void)
{
   static pthread_once_t once = PTHREAD_ONCE_INIT;
   static bool warned;

   pthread_once(&once, iosurface_policy_init);

   if (iosurface_override == 0)
      return false;

   if (!(server_capabilities & APPLE_DRI_CAP_IOSURFACE) || !apple_glx_iosurface_registry_available()) {
      if (iosurface_override == 1 && !warned) {
         warned = true;
         apple_glx_log_error("LIBGL_APPLEDRI_IOSURFACE=1, but the X server or libQuartzDRI.dylib lacks "
                             "support for it.  Using the legacy transport.");
      }
      return false;
   }

   return true;
}

/* LIBGL_APPLEDRI_LAYERHOST=0 keeps the IOSurface copy of the X server, and 1 asks for the hosted layer.  The
 * default is the hosted layer when the server and this system have it.
 */
bool
apple_glx_layerhost_enabled(void)
{
   static bool warned;
   const char *value = getenv("LIBGL_APPLEDRI_LAYERHOST");
   bool forced = value != NULL && value[0] != '\0' && atoi(value) != 0;

   if (value != NULL && value[0] != '\0' && !forced)
      return false;

   if (!(server_capabilities & APPLE_DRI_CAP_CALAYERHOST) || !apple_glx_iosurface_layer_available()) {
      if (forced && !warned) {
         warned = true;
         apple_glx_log_error("LIBGL_APPLEDRI_LAYERHOST=1, but the X server or this system cannot host a layer.  "
                             "Using the IOSurface copy.");
      }
      return false;
   }

   return true;
}

bool
apple_glx_iosurface_forced(void)
{
   return iosurface_override == 1;
}

/* Only the legacy transport needs the shape events.  The IOSurface transport copies the whole surface into the window
 * of the server, which clips it.
 */
void
apple_glx_legacy_surface_prepare(Display * dpy)
{
   static bool done;

   if (done || !apple_glx_os_workarounds_enabled() || !apple_glx_surface_mask_enable())
      return;

   done = true;
   XAppleDRISelectSurfaceShape(dpy, True);
}

static Bool
surface_shape_handler(Display * dpy, unsigned int uid, unsigned int width, unsigned int height, int nboxes,
                      const short *boxes)
{
   return apple_glx_surface_mask_set_shape(uid, width, height, nboxes, boxes) ? True : False;
}

xp_client_id
apple_glx_get_client_id(void)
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

/* Return true if an error occurred. */
bool
apple_init_glx(Display * dpy)
{
   int eventBase, errorBase;
   int major, minor, patch;

   if (!XAppleDRIQueryExtension(dpy, &eventBase, &errorBase))
      return true;

   if (!XAppleDRIQueryVersion(dpy, &major, &minor, &patch, &server_capabilities))
      return true;

   if (!initialized) {
      apple_glx_log_init();

      apple_glx_log_info("Initializing libGL.");

      apple_cgl_init();
      (void) apple_glx_get_client_id();

      XAppleDRISetSurfaceNotifyHandler(surface_notify_handler);
      XAppleDRISetSurfaceSizeHandler(surface_size_handler);
      XAppleDRISetSurfaceDisplayHandler(surface_display_handler);
      XAppleDRISetSurfaceShapeHandler(surface_shape_handler);
      XAppleDRISetBufferIdleHandler(apple_glx_surface_buffer_idle);
      apple_glx_iosurface_load(apple_cgl_get_dl_handle());

      /* This should really be per display. */
      dri_event_base = eventBase;
      initialized = true;
   }

   /* The server sends the visible region of each surface from AppleDRI 1.1 on. */
   if ((major > 1 || (major == 1 && minor >= 1)) && !apple_glx_iosurface_enabled())
      apple_glx_legacy_surface_prepare(dpy);

   return false;
}

void
apple_glx_swap_buffers(Display * dpy, void *ptr)
{
   struct apple_glx_context *ac = ptr;

   if (ac->drawable && APPLE_GLX_DRAWABLE_SURFACE == ac->drawable->type && ac->drawable->types.surface.iosurface) {
      apple_glx_surface_present(dpy, ac);
      return;
   }

   struct apple_glx_upgrade up;
   bool upgrading = apple_glx_surface_upgrade_begin(dpy, ac, &up);

   XAppleDRIResendSurfaceShape(dpy);

   apple_cgl.flush_drawable(ac->context_obj);

   if (upgrading)
      apple_glx_surface_upgrade_commit(dpy, ac, &up);
}

void
apple_glx_waitx(Display * dpy, void *ptr)
{
   struct apple_private_context *ac = ptr;

   (void) ac;

   glFlush();
   glFinish();
   XSync(dpy, False);
}
