/* $XFree86: xc/lib/GL/dri/XF86dri.c,v 1.12 2001/08/27 17:40:57 dawes Exp $ */
/**************************************************************************

Copyright 1998-1999 Precision Insight, Inc., Cedar Park, Texas.
Copyright 2000 VA Linux Systems, Inc.
Copyright (c) 2002, 2008 Apple Computer, Inc.
All Rights Reserved.

Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the
"Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish,
distribute, sub license, and/or sell copies of the Software, and to
permit persons to whom the Software is furnished to do so, subject to
the following conditions:

The above copyright notice and this permission notice (including the
next paragraph) shall be included in all copies or substantial portions
of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.
IN NO EVENT SHALL PRECISION INSIGHT AND/OR ITS SUPPLIERS BE LIABLE FOR
ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

**************************************************************************/

/*
 * Authors:
 *   Kevin E. Martin <martin@valinux.com>
 *   Jens Owen <jens@valinux.com>
 *   Rickard E. (Rik) Faith <faith@valinux.com>
 *
 */

/* THIS IS NOT AN X CONSORTIUM STANDARD */

#include <X11/Xlibint.h>
#include "appledristr.h"
#include <X11/extensions/Xext.h>
#include <X11/extensions/extutil.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>

static XExtensionInfo _appledri_info_data;
static XExtensionInfo *appledri_info = &_appledri_info_data;
static char *appledri_extension_name = APPLEDRINAME;

#define AppleDRICheckExtension(dpy,i,val) \
  XextCheckExtension (dpy, i, appledri_extension_name, val)

/*****************************************************************************
 *                                                                           *
 *			   private utility routines                          *
 *                                                                           *
 *****************************************************************************/

static int close_display(Display * dpy, XExtCodes * extCodes);
static Bool wire_to_event(Display * dpy, XEvent * re, xEvent * event);

static /* const */ XExtensionHooks appledri_extension_hooks = {
   NULL,                        /* create_gc */
   NULL,                        /* copy_gc */
   NULL,                        /* flush_gc */
   NULL,                        /* free_gc */
   NULL,                        /* create_font */
   NULL,                        /* free_font */
   close_display,               /* close_display */
   wire_to_event,               /* wire_to_event */
   NULL,                        /* event_to_wire */
   NULL,                        /* error */
   NULL,                        /* error_string */
};

static
XEXT_GENERATE_FIND_DISPLAY(find_display, appledri_info,
                           appledri_extension_name,
                           &appledri_extension_hooks,
                           AppleDRINumberEvents, NULL)

/* The state of shape events for one display, in XExtDisplayInfo.data.  Xlib holds the display lock in wire_to_event,
 * and the other users take it, so the state needs no other lock.
 */
struct shape_state
{
   bool enabled;                /* the server sends shape events */
   bool resend;                 /* a region was lost, see shape_resend_hint */
   bool resent;                 /* last_resend is set */
   uint64_t last_resend;        /* monotonic time of the last resend, in ns */

   bool open;                   /* a run is open */
   unsigned int uid, count, width, height, received;
   short boxes[AppleDRISurfaceShapeMaxBoxes * 4];
};

struct shape_region
{
   unsigned int uid, width, height;
   int nboxes;                  /* -1 for an unknown region */
   const short *boxes;
};

_Static_assert(sizeof(xAppleDRISurfaceShapeEvent) == sz_xAppleDRISurfaceShapeEvent,
               "xAppleDRISurfaceShapeEvent must fill an xEvent");

/* Set when a region may be lost.  XAppleDRIResendSurfaceShape reads it without the display lock, so the common case
 * costs one load.  A thread that has no display can set it.  Only XAppleDRIResendSurfaceShape clears it.
 */
static bool shape_resend_hint;

static void
shape_set_resend(struct shape_state *st)
{
   if (st != NULL)
      st->resend = true;
   __atomic_store_n(&shape_resend_hint, true, __ATOMIC_RELEASE);
}

/* The handlers of the IOSurface events.  Each is a list, because the AppleGL client and the zink client of libGL can
 * live in one process, and each registers its own handler.  A registration adds the handler once.  NULL removes all
 * handlers of the list.  An event calls a copy of the list, so a handler can run while another thread registers.
 */
#define MAX_EVENT_HANDLERS 4

static pthread_mutex_t handlers_lock = PTHREAD_MUTEX_INITIALIZER;

#define HANDLER_ADD(array, fun) \
   do { \
      unsigned slot_; \
      pthread_mutex_lock(&handlers_lock); \
      if ((fun) == NULL) { \
         memset((array), 0, sizeof(array)); \
      } \
      else { \
         for (slot_ = 0; slot_ < MAX_EVENT_HANDLERS && (array)[slot_] != (fun); slot_++) { \
            if ((array)[slot_] == NULL) { \
               (array)[slot_] = (fun); \
               break; \
            } \
         } \
      } \
      pthread_mutex_unlock(&handlers_lock); \
   } while (0)

#define HANDLER_CALL(array, ...) \
   do { \
      __typeof__(array) copy_; \
      pthread_mutex_lock(&handlers_lock); \
      memcpy(copy_, (array), sizeof(array)); \
      pthread_mutex_unlock(&handlers_lock); \
      for (unsigned slot_ = 0; slot_ < MAX_EVENT_HANDLERS; slot_++) { \
         if (copy_[slot_] != NULL) \
            copy_[slot_](__VA_ARGS__); \
      } \
   } while (0)

static void (*surface_notify_handler) (Display *dpy, unsigned int uid, int kind);
static void (*surface_size_handlers[MAX_EVENT_HANDLERS]) (Display *dpy, unsigned int uid, unsigned int width,
                                                          unsigned int height);

static void (*surface_display_handlers[MAX_EVENT_HANDLERS]) (Display *dpy, unsigned int uid, unsigned int display,
                                                             unsigned int scale);

/* The display of the last Changed events.  The first event of a surface comes before the reply of the request that
 * created it, so no ring has the uid yet.  The ring asks for the entry when it gets the uid.
 */
#define DISPLAY_CACHE_SIZE 8

static struct {
   unsigned int uid, display, scale;
} display_cache[DISPLAY_CACHE_SIZE];
static unsigned int display_cache_next;
static pthread_mutex_t display_cache_lock = PTHREAD_MUTEX_INITIALIZER;

static void
display_cache_store(unsigned int uid, unsigned int display, unsigned int scale)
{
   unsigned int i;

   pthread_mutex_lock(&display_cache_lock);
   for (i = 0; i < DISPLAY_CACHE_SIZE && display_cache[i].uid != uid; i++)
      ;
   if (i == DISPLAY_CACHE_SIZE) {
      i = display_cache_next++ % DISPLAY_CACHE_SIZE;
      display_cache[i].uid = uid;
   }
   display_cache[i].display = display;
   display_cache[i].scale = scale;
   pthread_mutex_unlock(&display_cache_lock);
}

Bool
XAppleDRIGetSurfaceDisplay(unsigned int uid, unsigned int *display, unsigned int *scale)
{
   Bool found = False;

   pthread_mutex_lock(&display_cache_lock);
   for (unsigned int i = 0; uid != 0 && i < DISPLAY_CACHE_SIZE; i++) {
      if (display_cache[i].uid == uid) {
         *display = display_cache[i].display;
         *scale = display_cache[i].scale;
         found = True;
         break;
      }
   }
   pthread_mutex_unlock(&display_cache_lock);

   return found;
}

static Bool (*surface_shape_handler) (Display *dpy, unsigned int uid, unsigned int width, unsigned int height,
                                      int nboxes, const short *boxes);

static void (*buffer_idle_handlers[MAX_EVENT_HANDLERS]) (Display *dpy, unsigned int uid, unsigned int index);

static int
close_display(Display *dpy, XExtCodes *codes)
{
   XExtDisplayInfo *info = XextFindDisplay(appledri_info, dpy);

   (void) codes;

   if (info != NULL) {
      free(info->data);
      info->data = NULL;
   }

   return XextRemoveDisplay(appledri_info, dpy);
}

void *
XAppleDRISetSurfaceNotifyHandler(void (*fun) (Display *dpy, unsigned int uid, int kind))
{
   void *old = surface_notify_handler;
   surface_notify_handler = fun;
   return old;
}

void *
XAppleDRISetSurfaceSizeHandler(void (*fun) (Display *dpy, unsigned int uid, unsigned int width, unsigned int height))
{
   HANDLER_ADD(surface_size_handlers, fun);
   return NULL;
}

void *
XAppleDRISetSurfaceDisplayHandler(void (*fun) (Display *dpy, unsigned int uid, unsigned int display,
                                               unsigned int scale))
{
   HANDLER_ADD(surface_display_handlers, fun);
   return NULL;
}

void *
XAppleDRISetSurfaceShapeHandler(Bool (*fun) (Display *dpy, unsigned int uid, unsigned int width,
                                             unsigned int height, int nboxes, const short *boxes))
{
   void *old = surface_shape_handler;
   surface_shape_handler = fun;
   return old;
}

void *
XAppleDRISetBufferIdleHandler(void (*fun) (Display *dpy, unsigned int uid, unsigned int index))
{
   HANDLER_ADD(buffer_idle_handlers, fun);
   return NULL;
}

/* Close the open run and give an unknown region for its uid.  Return the number of regions in out.  The server sends
 * each region only once, so the client must ask for the lost region again.
 */
static int
shape_drop(struct shape_state *st, struct shape_region *out)
{
   if (!st->open)
      return 0;

   st->open = false;
   shape_set_resend(st);

   out->uid = st->uid;
   out->width = st->width;
   out->height = st->height;
   out->nboxes = -1;
   out->boxes = NULL;
   return 1;
}

/* Check a box before it goes into the array.  Return false for a bad box. */
static bool
shape_add_box(struct shape_state *st, int x1, int y1, int x2, int y2)
{
   short *box;

   if (x1 < 0 || x1 >= x2 || x2 > (int) st->width || y1 < 0 || y1 >= y2 || y2 > (int) st->height)
      return false;

   box = &st->boxes[st->received * 4];
   box[0] = x1;
   box[1] = y1;
   box[2] = x2;
   box[3] = y2;
   st->received++;
   return true;
}

/* Add one shape event to the run.  Return the number of regions in out (0, 1 or 2): an unknown region for each run
 * that the event drops, and the region that the event completes.  It calls no Xlib function, so a test can call it.
 */
static int
shape_add(struct shape_state *st, const xAppleDRISurfaceShapeEvent *ev, struct shape_region out[2])
{
   unsigned int count = ev->count, width = ev->width, height = ev->height;
   int n = 0;

   if (ev->first == 0) {
      n = shape_drop(st, &out[0]);

      if (count == AppleDRISurfaceShapeUnknown || count > AppleDRISurfaceShapeMaxBoxes ||
          width == 0 || width > AppleDRISurfaceShapeMaxSize ||
          height == 0 || height > AppleDRISurfaceShapeMaxSize) {
         out[n].uid = ev->arg;
         out[n].width = width;
         out[n].height = height;
         out[n].nboxes = -1;
         out[n].boxes = NULL;
         return n + 1;
      }

      st->open = true;
      st->uid = ev->arg;
      st->count = count;
      st->width = width;
      st->height = height;
      st->received = 0;
   }
   else if (!st->open) {
      /* The rest of a dropped run. */
      return 0;
   }
   else if (ev->arg != st->uid || count != st->count || width != st->width || height != st->height ||
            ev->first != st->received) {
      return shape_drop(st, &out[0]);
   }

   if (st->received < st->count && !shape_add_box(st, ev->x1_0, ev->y1_0, ev->x2_0, ev->y2_0))
      return n + shape_drop(st, &out[n]);

   if (st->received < st->count && !shape_add_box(st, ev->x1_1, ev->y1_1, ev->x2_1, ev->y2_1))
      return n + shape_drop(st, &out[n]);

   if (st->received == st->count) {
      st->open = false;
      out[n].uid = st->uid;
      out[n].width = st->width;
      out[n].height = st->height;
      out[n].nboxes = (int) st->count;
      out[n].boxes = st->boxes;
      n++;
   }

   return n;
}

/* Return true if a resend is due at the monotonic time now (in ns), and record it.  The limit of one resend each
 * second keeps a server that sends regions for unknown surfaces from causing a request on each GL call.
 */
static bool
shape_resend_due(struct shape_state *st, uint64_t now)
{
   if (!st->enabled || !st->resend)
      return false;

   if (st->resent && now - st->last_resend < 1000000000ull)
      return false;

   st->resend = false;
   st->resent = true;
   st->last_resend = now;
   return true;
}

static void
shape_deliver(Display *dpy, struct shape_state *st, const struct shape_region *regions, int n)
{
   int i;

   for (i = 0; i < n; i++) {
      if (surface_shape_handler != NULL &&
          !(*surface_shape_handler) (dpy, regions[i].uid, regions[i].width, regions[i].height,
                                     regions[i].nboxes, regions[i].boxes))
         shape_set_resend(st);
   }
}

static Bool
wire_to_event(Display *dpy, XEvent *re, xEvent *event)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRINotifyEvent *sevent;
   struct shape_state *st;
   struct shape_region regions[2];
   int n;

   AppleDRICheckExtension(dpy, info, False);

   st = (struct shape_state *) info->data;

   switch ((event->u.u.type & 0x7f) - info->codes->first_event) {
   case AppleDRISurfaceNotify:
      sevent = (xAppleDRINotifyEvent *) event;

      if (sevent->kind == AppleDRISurfaceNotifyShape) {
         /* Ignore shape events that the client did not ask for. */
         if (st != NULL && st->enabled) {
            n = shape_add(st, (const xAppleDRISurfaceShapeEvent *) event, regions);
            shape_deliver(dpy, st, regions, n);
         }
         return False;
      }

      /* A buffer idle event is not part of a shape run, and the client has no Changed event for it. */
      if (sevent->kind == AppleDRISurfaceNotifyBufferIdle) {
         const xAppleDRISurfaceBufferIdleEvent *ie = (const xAppleDRISurfaceBufferIdleEvent *) event;

         HANDLER_CALL(buffer_idle_handlers, dpy, (unsigned int) ie->arg, (unsigned int) ie->index);
         return False;
      }

      /* The server sends a run with no other event in it. */
      if (st != NULL) {
         n = shape_drop(st, regions);
         shape_deliver(dpy, st, regions, n);
      }

      if (sevent->kind == AppleDRISurfaceNotifyChanged)
         HANDLER_CALL(surface_size_handlers, dpy, (unsigned int) sevent->arg, sevent->width, sevent->height);

      if (sevent->kind == AppleDRISurfaceNotifyChanged) {
         unsigned int scale = sevent->scale != 0 ? sevent->scale : 1;

         display_cache_store((unsigned int) sevent->arg, sevent->display, scale);
         HANDLER_CALL(surface_display_handlers, dpy, (unsigned int) sevent->arg, sevent->display, scale);
      }

      if (surface_notify_handler != NULL) {
         (*surface_notify_handler) (dpy, (unsigned int) sevent->arg,
                                    (int) sevent->kind);
      }
      return False;
   }
   return False;
}

/*****************************************************************************
 *                                                                           *
 *		    public Apple-DRI Extension routines                      *
 *                                                                           *
 *****************************************************************************/

#if 0
#include <stdio.h>
#define TRACE(msg)  fprintf(stderr, "AppleDRI%s\n", msg);
#else
#define TRACE(msg)
#endif


Bool
XAppleDRIQueryExtension(Display *dpy, int *event_basep, int *error_basep)
{
   XExtDisplayInfo *info = find_display(dpy);

   TRACE("QueryExtension...");
   if (XextHasExtension(info)) {
      *event_basep = info->codes->first_event;
      *error_basep = info->codes->first_error;
      TRACE("QueryExtension... return True");
      return True;
   }
   else {
      TRACE("QueryExtension... return False");
      return False;
   }
}

Bool
XAppleDRIQueryVersion(Display *dpy, int *majorVersion, int *minorVersion,
                      int *patchVersion, unsigned int *capabilities)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRIQueryVersionReply rep;
   xAppleDRIQueryVersionReq *req;

   TRACE("QueryVersion...");
   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   GetReq(AppleDRIQueryVersion, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRIQueryVersion;
   if (!_XReply(dpy, (xReply *) & rep, 0, xFalse)) {
      UnlockDisplay(dpy);
      SyncHandle();
      TRACE("QueryVersion... return False");
      return False;
   }
   *majorVersion = rep.majorVersion;
   *minorVersion = rep.minorVersion;
   *patchVersion = rep.patchVersion;
   /* A server before 1.2 has no capabilities word, and sends whatever is in the unused field. */
   if (capabilities != NULL) {
      *capabilities = (rep.majorVersion > 1 || (rep.majorVersion == 1 && rep.minorVersion >= 2)) ?
                      rep.capabilities : 0;
      /* Bit 1 means the CreateHostedSurface request, which only a server of 1.3 or later has. */
      if (rep.majorVersion == 1 && rep.minorVersion < 3)
         *capabilities &= ~APPLE_DRI_CAP_CALAYERHOST;
   }
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("QueryVersion... return True");
   return True;
}

Bool
XAppleDRIQueryDirectRenderingCapable(Display *dpy, int screen, Bool *isCapable)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRIQueryDirectRenderingCapableReply rep;
   xAppleDRIQueryDirectRenderingCapableReq *req;

   TRACE("QueryDirectRenderingCapable...");
   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   GetReq(AppleDRIQueryDirectRenderingCapable, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRIQueryDirectRenderingCapable;
   req->screen = screen;
   if (!_XReply(dpy, (xReply *) & rep, 0, xFalse)) {
      UnlockDisplay(dpy);
      SyncHandle();
      TRACE("QueryDirectRenderingCapable... return False");
      return False;
   }
   *isCapable = rep.isCapable;
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("QueryDirectRenderingCapable... return True");
   return True;
}

Bool
XAppleDRIAuthConnection(Display *dpy, int screen, unsigned int magic)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRIAuthConnectionReq *req;
   xAppleDRIAuthConnectionReply rep;

   TRACE("AuthConnection...");
   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   GetReq(AppleDRIAuthConnection, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRIAuthConnection;
   req->screen = screen;
   req->magic = magic;
   rep.authenticated = 0;
   if (!_XReply(dpy, (xReply *) & rep, 0, xFalse) || !rep.authenticated) {
      UnlockDisplay(dpy);
      SyncHandle();
      TRACE("AuthConnection... return False");
      return False;
   }
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("AuthConnection... return True");
   return True;
}

Bool
XAppleDRICreateSurface(Display *dpy, int screen, Drawable drawable,
                       unsigned int client_id, unsigned int key[2],
                       unsigned int *uid)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRICreateSurfaceReply rep;
   xAppleDRICreateSurfaceReq *req;

   TRACE("CreateSurface...");
   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   GetReq(AppleDRICreateSurface, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRICreateSurface;
   req->screen = screen;
   req->drawable = drawable;
   req->client_id = client_id;
   rep.key_0 = rep.key_1 = rep.uid = 0;
   if (!_XReply(dpy, (xReply *) & rep, 0, xFalse) || !rep.key_0) {
      UnlockDisplay(dpy);
      SyncHandle();
      TRACE("CreateSurface... return False");
      return False;
   }
   key[0] = rep.key_0;
   key[1] = rep.key_1;
   *uid = rep.uid;
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("CreateSurface... return True");
   return True;
}

Bool
XAppleDRIDestroySurface(Display *dpy, int screen, Drawable drawable)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRIDestroySurfaceReq *req;

   TRACE("DestroySurface...");
   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   GetReq(AppleDRIDestroySurface, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRIDestroySurface;
   req->screen = screen;
   req->drawable = drawable;
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("DestroySurface... return True");
   return True;
}

Bool
XAppleDRISelectSurfaceShape(Display *dpy, Bool enable)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRISelectSurfaceShapeReq *req;
   struct shape_state *st;

   TRACE("SelectSurfaceShape...");
   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   st = (struct shape_state *) info->data;
   if (st == NULL && enable) {
      st = calloc(1, sizeof(*st));
      if (st == NULL) {
         UnlockDisplay(dpy);
         SyncHandle();
         TRACE("SelectSurfaceShape... return False");
         return False;
      }
      info->data = (XPointer) st;
   }
   if (st != NULL) {
      st->enabled = enable;
      if (!enable)
         st->open = false;
   }
   GetReq(AppleDRISelectSurfaceShape, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRISelectSurfaceShape;
   req->enable = enable ? xTrue : xFalse;
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("SelectSurfaceShape... return True");
   return True;
}

Bool
XAppleDRICreateSharedSurface(Display *dpy, int screen, Drawable drawable, unsigned int client_id,
                             const unsigned char cookie[QuartzDRISharedSurfaceCookieSize], unsigned int width,
                             unsigned int height, unsigned int nbuffers, unsigned int format, unsigned int *uid)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRICreateSharedSurfaceReply rep;
   xAppleDRICreateSharedSurfaceReq *req;

   TRACE("CreateSharedSurface...");
   AppleDRICheckExtension(dpy, info, False);

   /* The server checks these too.  A request it rejects is an X error, which kills a client with the default
    * handler, so do not send one that is wrong.
    */
   if (width == 0 || width > 0xffff || height == 0 || height > 0xffff ||
       nbuffers < QuartzDRISharedSurfaceMinBuffers || nbuffers > QuartzDRISharedSurfaceMaxBuffers ||
       format != QuartzDRISharedSurfaceFormatBGRA8 || cookie == NULL || uid == NULL)
      return False;

   LockDisplay(dpy);
   GetReq(AppleDRICreateSharedSurface, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRICreateSharedSurface;
   req->screen = screen;
   req->drawable = drawable;
   req->client_id = client_id;
   memcpy(req->cookie, cookie, QuartzDRISharedSurfaceCookieSize);
   req->width = width;
   req->height = height;
   req->nbuffers = nbuffers;
   req->format = format;
   req->pad1 = 0;
   rep.uid = 0;
   if (!_XReply(dpy, (xReply *) & rep, 0, xFalse) || rep.uid == 0) {
      UnlockDisplay(dpy);
      SyncHandle();
      TRACE("CreateSharedSurface... return False");
      return False;
   }
   *uid = rep.uid;
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("CreateSharedSurface... return True");
   return True;
}

Bool
XAppleDRICreateHostedSurface(Display *dpy, int screen, Drawable drawable, unsigned int client_id,
                             const unsigned char cookie[QuartzDRISharedSurfaceCookieSize], unsigned int width,
                             unsigned int height, unsigned int *uid)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRICreateSharedSurfaceReply rep;
   xAppleDRICreateHostedSurfaceReq *req;

   TRACE("CreateHostedSurface...");
   AppleDRICheckExtension(dpy, info, False);

   /* A request that the server rejects is an X error, which kills a client with the default handler. */
   if (width == 0 || width > 0xffff || height == 0 || height > 0xffff || cookie == NULL || uid == NULL)
      return False;

   LockDisplay(dpy);
   GetReq(AppleDRICreateHostedSurface, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRICreateHostedSurface;
   req->screen = screen;
   req->drawable = drawable;
   req->client_id = client_id;
   memcpy(req->cookie, cookie, QuartzDRISharedSurfaceCookieSize);
   req->width = width;
   req->height = height;
   req->nbuffers = 0;
   req->format = 0;
   req->pad1 = 0;
   rep.uid = 0;
   if (!_XReply(dpy, (xReply *) & rep, 0, xFalse) || rep.uid == 0) {
      UnlockDisplay(dpy);
      SyncHandle();
      TRACE("CreateHostedSurface... return False");
      return False;
   }
   *uid = rep.uid;
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("CreateHostedSurface... return True");
   return True;
}

Bool
XAppleDRIPresentSharedSurface(Display *dpy, int screen, Drawable drawable, unsigned int index, unsigned int flags,
                              unsigned int x, unsigned int y, unsigned int width, unsigned int height)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRIPresentSharedSurfaceReq *req;

   TRACE("PresentSharedSurface...");
   AppleDRICheckExtension(dpy, info, False);

   if (index >= QuartzDRISharedSurfaceMaxBuffers || flags != 0 || x > 0xffff || y > 0xffff ||
       width > 0xffff || height > 0xffff)
      return False;

   /* All zero is the whole surface.  Any other damage must not be empty. */
   if ((x != 0 || y != 0 || width != 0 || height != 0) && (width == 0 || height == 0))
      return False;

   LockDisplay(dpy);
   GetReq(AppleDRIPresentSharedSurface, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRIPresentSharedSurface;
   req->screen = screen;
   req->drawable = drawable;
   req->index = index;
   req->flags = flags;
   req->x = x;
   req->y = y;
   req->width = width;
   req->height = height;
   req->pad1 = 0;
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("PresentSharedSurface... return True");
   return True;
}

void
XAppleDRIRequestSurfaceShapeResend(void)
{
   __atomic_store_n(&shape_resend_hint, true, __ATOMIC_RELEASE);
}

void
XAppleDRIResendSurfaceShape(Display *dpy)
{
   XExtDisplayInfo *info;
   xAppleDRISelectSurfaceShapeReq *req;
   struct shape_state *st;
   struct timespec now;

   if (!__atomic_load_n(&shape_resend_hint, __ATOMIC_ACQUIRE))
      return;

   info = find_display(dpy);
   if (!XextHasExtension(info))
      return;

   LockDisplay(dpy);
   st = (struct shape_state *) info->data;
   if (st == NULL || !st->enabled) {
      UnlockDisplay(dpy);
      return;
   }

   /* Clear the hint before the flag is read, so that a loss that comes later sets it again. */
   if (__atomic_exchange_n(&shape_resend_hint, false, __ATOMIC_ACQ_REL))
      st->resend = true;

   if (!st->resend) {
      UnlockDisplay(dpy);
      return;
   }

   if (clock_gettime(CLOCK_MONOTONIC, &now) != 0 ||
       !shape_resend_due(st, (uint64_t) now.tv_sec * 1000000000ull + (uint64_t) now.tv_nsec)) {
      /* Keep the hint, so that the resend happens when it is due. */
      shape_set_resend(st);
      UnlockDisplay(dpy);
      return;
   }
   GetReq(AppleDRISelectSurfaceShape, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRISelectSurfaceShape;
   req->enable = xTrue;
   UnlockDisplay(dpy);
   SyncHandle();
   TRACE("ResendSurfaceShape");
}

Bool
XAppleDRICreateSharedBuffer(Display * dpy, int screen, Drawable drawable,
                            Bool doubleSwap, char *path, size_t pathlen,
                            int *width, int *height)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRICreateSharedBufferReq *req;
   xAppleDRICreateSharedBufferReply rep;

   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   GetReq(AppleDRICreateSharedBuffer, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRICreateSharedBuffer;
   req->screen = screen;
   req->drawable = drawable;
   req->doubleSwap = doubleSwap;


   if (!_XReply(dpy, (xReply *) & rep, 0, xFalse)) {
      puts("REPLY ERROR");

      UnlockDisplay(dpy);
      SyncHandle();
      return False;
   }

   /* printf("rep.stringLength %d\n", (int) rep.stringLength); */

   if (rep.stringLength > 0 && rep.stringLength <= pathlen) {
      _XReadPad(dpy, path, rep.stringLength);

      /* printf("path: %s\n", path); */

      *width = rep.width;
      *height = rep.height;

      UnlockDisplay(dpy);
      SyncHandle();
      return True;
   }

   UnlockDisplay(dpy);
   SyncHandle();

   return False;
}

Bool
XAppleDRISwapBuffers(Display * dpy, int screen, Drawable drawable)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRISwapBuffersReq *req;

   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   GetReq(AppleDRISwapBuffers, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRISwapBuffers;
   req->screen = screen;
   req->drawable = drawable;
   UnlockDisplay(dpy);
   SyncHandle();

   return True;
}

Bool
XAppleDRICreatePixmap(Display * dpy, int screen, Drawable drawable,
                      int *width, int *height, int *pitch, int *bpp,
                      size_t * size, char *bufname, size_t bufnamesize)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRICreatePixmapReq *req;
   xAppleDRICreatePixmapReply rep;

   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   GetReq(AppleDRICreatePixmap, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRICreatePixmap;
   req->screen = screen;
   req->drawable = drawable;

   if (!_XReply(dpy, (xReply *) & rep, 0, xFalse)) {
      UnlockDisplay(dpy);
      SyncHandle();
      return False;
   }

   /*
      printf("rep.stringLength %d\n", (int) rep.stringLength);
    */

   if (rep.stringLength > 0 && rep.stringLength <= bufnamesize) {
      _XReadPad(dpy, bufname, rep.stringLength);

      /* printf("path: %s\n", bufname); */

      *width = rep.width;
      *height = rep.height;
      *pitch = rep.pitch;
      *bpp = rep.bpp;
      *size = rep.size;

      UnlockDisplay(dpy);
      SyncHandle();
      return True;
   }
   else if (rep.stringLength > 0) {
      _XEatData(dpy, rep.stringLength);
   }

   UnlockDisplay(dpy);
   SyncHandle();

   return True;
}

/* 
 * Call it a drawable, because we really don't know what it is
 * until it reaches the server, and we should keep that in mind.
 */
Bool
XAppleDRIDestroyPixmap(Display * dpy, Pixmap drawable)
{
   XExtDisplayInfo *info = find_display(dpy);
   xAppleDRIDestroyPixmapReq *req;

   AppleDRICheckExtension(dpy, info, False);

   LockDisplay(dpy);
   GetReq(AppleDRIDestroyPixmap, req);
   req->reqType = info->codes->major_opcode;
   req->driReqType = X_AppleDRIDestroyPixmap;
   req->drawable = drawable;
   UnlockDisplay(dpy);
   SyncHandle();

   return True;
}
