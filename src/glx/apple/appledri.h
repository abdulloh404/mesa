/* $XFree86: xc/lib/GL/dri/xf86dri.h,v 1.7 2000/12/07 20:26:02 dawes Exp $ */
/**************************************************************************

Copyright 1998-1999 Precision Insight, Inc., Cedar Park, Texas.
Copyright 2000 VA Linux Systems, Inc.
Copyright (c) 2002, 2008, 2009 Apple Computer, Inc.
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

#ifndef _APPLEDRI_H_
#define _APPLEDRI_H_

#include <X11/Xlib.h>
#include <X11/Xfuncproto.h>

#define X_AppleDRIQueryVersion			0
#define X_AppleDRIQueryDirectRenderingCapable	1
#define X_AppleDRICreateSurface			2
#define X_AppleDRIDestroySurface		3
#define X_AppleDRIAuthConnection                4
#define X_AppleDRICreateSharedBuffer            5
#define X_AppleDRISwapBuffers                   6
#define X_AppleDRICreatePixmap                  7
#define X_AppleDRIDestroyPixmap                 8
#define X_AppleDRISelectSurfaceShape            9
#define X_AppleDRICreateSharedSurface         10
#define X_AppleDRIPresentSharedSurface        11
#define X_AppleDRICreateHostedSurface         12

/* Requests up to and including 18 were used in a previous version */

/* Events */
#define AppleDRIObsoleteEvent1		0
#define AppleDRIObsoleteEvent2		1
#define AppleDRIObsoleteEvent3		2
#define AppleDRISurfaceNotify		3
#define AppleDRINumberEvents		4

/* Errors */
#define AppleDRIClientNotLocal		0
#define AppleDRIOperationNotSupported	1
#define AppleDRINumberErrors		(AppleDRIOperationNotSupported + 1)

/* Kinds of SurfaceNotify events: */
#define AppleDRISurfaceNotifyChanged	0
#define AppleDRISurfaceNotifyDestroyed	1
#define AppleDRISurfaceNotifyShape	2
#define AppleDRISurfaceNotifyBufferIdle 3

/* Capability bits in xAppleDRIQueryVersionReply.capabilities (protocol 1.2 and later; 0 on a server before 1.2) */
#define APPLE_DRI_CAP_IOSURFACE   (1u << 0)     /* CreateSharedSurface with IOSurface buffers */
/* APPLE_DRI_CAP_CALAYERHOST needs protocol 1.3. */
#define APPLE_DRI_CAP_CALAYERHOST (1u << 1)     /* CreateHostedSurface with a CALayer hosting token */

/* Limits and values of the shared surface requests */
#define QuartzDRISharedSurfaceMinBuffers 2
#define QuartzDRISharedSurfaceMaxBuffers 4
#define QuartzDRISharedSurfaceFormatBGRA8 0      /* 8 bit BGRA, premultiplied alpha; the only format */
#define QuartzDRISharedSurfaceCookieSize 16

/* Limits of the region in a run of shape events */
#define AppleDRISurfaceShapeMaxBoxes	1024
#define AppleDRISurfaceShapeMaxSize	32767
#define AppleDRISurfaceShapeUnknown	0xffff

#ifndef _APPLEDRI_SERVER_

typedef struct
{
   int type;                    /* of event */
   unsigned long serial;        /* # of last request processed by server */
   Bool send_event;             /* true if this came from a SendEvent request */
   Display *display;            /* Display the event was read from */
   Window window;               /* window of event */
   Time time;                   /* server timestamp when event happened */
   int kind;                    /* subtype of event */
   int arg;
} XAppleDRINotifyEvent;

_XFUNCPROTOBEGIN
   Bool XAppleDRIQueryExtension(Display * dpy, int *event_base,
                                int *error_base);

/* capabilities receives the APPLE_DRI_CAP_* bits of the server, 0 for a server before 1.2.  It can be NULL. */
Bool XAppleDRIQueryVersion(Display * dpy, int *majorVersion,
                           int *minorVersion, int *patchVersion,
                           unsigned int *capabilities);

Bool XAppleDRIQueryDirectRenderingCapable(Display * dpy, int screen,
                                          Bool * isCapable);

void *XAppleDRISetSurfaceNotifyHandler(void (*fun) (Display * dpy,
                                                    unsigned uid, int kind));

/* The handler gets the window size of each Changed event before the notify handler does.  The size is 0 if the
 * server does not send it.  It runs with the display lock held.  The call adds the handler to the handlers that exist
 * and returns NULL.  A NULL handler removes all handlers.
 */
void *XAppleDRISetSurfaceSizeHandler(void (*fun) (Display * dpy, unsigned int uid, unsigned int width,
                                                  unsigned int height));

/* The handler gets the display and the pixel scale of each Changed event, before the notify handler does.  display is
 * a CGDirectDisplayID, or 0 if the server does not know it.  scale is 1 or more.  It runs with the display lock held.
 * The call adds the handler to the handlers that exist and returns NULL.  A NULL handler removes all handlers.
 */
void *XAppleDRISetSurfaceDisplayHandler(void (*fun) (Display * dpy, unsigned int uid, unsigned int display,
                                                     unsigned int scale));

/* The display and scale of the last Changed event of surface uid, from the cache of the last few surfaces.  The first
 * event of a surface comes before the reply that gives its uid, so a client reads it here once it has the uid.  Return
 * False if no event is cached.
 */
Bool XAppleDRIGetSurfaceDisplay(unsigned int uid, unsigned int *display, unsigned int *scale);

Bool XAppleDRIAuthConnection(Display * dpy, int screen, unsigned int magic);

Bool XAppleDRICreateSurface(Display * dpy, int screen, Drawable drawable,
                            unsigned int client_id, unsigned int key[2],
                            unsigned int *uid);

Bool XAppleDRIDestroySurface(Display * dpy, int screen, Drawable drawable);

Bool XAppleDRISynchronizeSurfaces(Display * dpy);

Bool XAppleDRICreateSharedBuffer(Display * dpy, int screen, Drawable drawable,
                                 Bool doubleSwap, char *path, size_t pathlen,
                                 int *width, int *height);

Bool XAppleDRISwapBuffers(Display * dpy, int screen, Drawable drawable);

Bool XAppleDRICreatePixmap(Display * dpy, int screen, Drawable drawable,
                           int *width, int *height, int *pitch, int *bpp,
                           size_t * size, char *bufname, size_t bufnamesize);

Bool XAppleDRIDestroyPixmap(Display * dpy, Pixmap pixmap);

/* Turn shape events on or off for the surfaces of this client.  The server sends the region of every surface of the
 * client each time the request turns them on, also when they are on already.  The client uses that to ask again for
 * lost regions.
 */
Bool XAppleDRISelectSurfaceShape(Display * dpy, Bool enable);

/* nboxes is -1 for an unknown region.  boxes holds nboxes groups of x1, y1, x2, y2 relative to the surface origin,
 * y down, with x2 and y2 exclusive.  The handler runs with the display lock held.  It returns False for a region that
 * it did not keep.
 */
void *XAppleDRISetSurfaceShapeHandler(Bool (*fun) (Display * dpy, unsigned int uid,
                                                   unsigned int width, unsigned int height,
                                                   int nboxes, const short *boxes));

/* Ask the server again for the regions of all surfaces after a region was lost.  It sends the request of
 * XAppleDRISelectSurfaceShape with enable true, at most once each second.  Call it without the display lock.  It
 * costs one atomic load when no region is lost.
 */
void XAppleDRIResendSurfaceShape(Display * dpy);

/* Note that a region was lost, so that the next XAppleDRIResendSurfaceShape asks again.  Any thread can call it, with
 * or without the display lock.
 */
void XAppleDRIRequestSurfaceShapeResend(void);

/* Create the shared surface of a drawable.  The server needs APPLE_DRI_CAP_IOSURFACE.  cookie holds the 16 raw bytes
 * of the cookie under which the client registered the nbuffers IOSurfaces.  It sends the cookie as it is.  The server
 * replaces the shared surface of the drawable when the request comes again.  Return False, with no X error, when the
 * arguments are out of range or the server did not make the surface.  *uid is not 0 on success.
 */
Bool XAppleDRICreateSharedSurface(Display * dpy, int screen, Drawable drawable,
                                  unsigned int client_id,
                                  const unsigned char cookie[QuartzDRISharedSurfaceCookieSize],
                                  unsigned int width, unsigned int height,
                                  unsigned int nbuffers, unsigned int format,
                                  unsigned int *uid);

/* Create the hosted surface of a drawable.  The server needs APPLE_DRI_CAP_CALAYERHOST.  cookie holds the 16 raw bytes
 * of the cookie under which the client registered the hosting token of its CAContext.  width and height are the size
 * of the layer in pixels.  The server shows the layer in the window and does no work for a frame.  It replaces the
 * hosted surface of the drawable when the request comes again.  Return False, with no X error, when the arguments are
 * out of range or the server did not make the surface.  *uid is not 0 on success.
 */
Bool XAppleDRICreateHostedSurface(Display * dpy, int screen, Drawable drawable,
                                  unsigned int client_id,
                                  const unsigned char cookie[QuartzDRISharedSurfaceCookieSize],
                                  unsigned int width, unsigned int height,
                                  unsigned int *uid);

/* Hand buffer index to the server.  The request has no reply.  Wait for the GPU work on the buffer before the call,
 * and do not render into the buffer before the buffer idle handler runs for it.  flags is 0.  x, y, width and height
 * are the damage in pixels of the surface.  All four zero mean the whole surface.
 */
Bool XAppleDRIPresentSharedSurface(Display * dpy, int screen, Drawable drawable,
                                   unsigned int index, unsigned int flags,
                                   unsigned int x, unsigned int y,
                                   unsigned int width, unsigned int height);

/* The handler runs with the display lock held, from the event loop of Xlib, when the server is done reading buffer
 * index of surface uid.  Events of a surface that the client replaced have the old uid.  The call adds the handler to
 * the handlers that exist, so two clients in one process get the events both.  It returns NULL.  A NULL handler
 * removes all handlers.
 */
void *XAppleDRISetBufferIdleHandler(void (*fun) (Display * dpy, unsigned int uid,
                                                 unsigned int index));

_XFUNCPROTOEND
#endif /* _APPLEDRI_SERVER_ */
#endif /* _APPLEDRI_H_ */
