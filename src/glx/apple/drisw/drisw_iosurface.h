/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * The macOS GLX loader side of presenting through shared IOSurfaces (AppleDRI 1.2, APPLE_DRI_CAP_IOSURFACE).  A ring is
 * a set of IOSurfaces that the loader registers with the QDRIRegistry and hands to the X server with
 * XAppleDRICreateSharedSurface.  The driver renders into the memory of the buffers and sends them back with present.
 *
 * LIBGL_APPLEDRI_IOSURFACE=0 turns the transport off.  LIBGL_APPLEDRI_IOSURFACE=loopback runs the ring without an X
 * server or a registry, for tests: present sends nothing, and writes the frame to the file named by
 * LIBGL_APPLEDRI_IOSURFACE_DUMP when that is set.
 */

#ifndef DRISW_IOSURFACE_H
#define DRISW_IOSURFACE_H

#include <stdbool.h>
#include <X11/Xlib.h>

#include "mesa_interface.h"

/* True when the ring can work on this display: the server has APPLE_DRI_CAP_IOSURFACE, and the registry is usable. */
bool drisw_iosurface_probe(Display *dpy);

/* Create the ring of a window.  It replaces the ring that the server has for the window.  The call never waits for the
 * registry: the first call starts the registration and returns DRI_SHARED_SURFACE_PENDING, and the caller presents the
 * frame another way.  The next calls with the same size poll the answer.  When the answer arrives, the call sends the
 * request to the server and returns DRI_SHARED_SURFACE_OK with the ring in *ring and the buffers.  A call with another
 * size starts again.  The registration ends after a timeout with DRI_SHARED_SURFACE_FAILED. */
enum dri_shared_surface_status drisw_iosurface_ring_create(Display *dpy, int screen, Drawable drawable,
                                                          unsigned width, unsigned height, unsigned nbuffers,
                                                          struct dri_shared_buffer *buffers, void **ring);

/* The drawable is gone: end a registration that is under way for it. */
void drisw_iosurface_drawable_destroy(Display *dpy, Drawable drawable);

unsigned drisw_iosurface_ring_acquire(void *ring);

void drisw_iosurface_ring_present(void *ring, unsigned index, unsigned x, unsigned y, unsigned width,
                                  unsigned height);

void drisw_iosurface_ring_destroy(void *ring);

/* The window size that the Changed events of the ring of drawable carried.  The call reads the events that already
 * arrived and sends no request with a reply: the reply of GetGeometry queues behind the flush of the window backing in
 * the server, which paced each frame to that flush.  Return false when the size is unknown (no ring, a loopback ring,
 * or an event without a size).  The caller then reads the geometry and gives it to
 * drisw_iosurface_set_window_size().
 */
bool drisw_iosurface_window_size(Display *dpy, Drawable drawable, unsigned *width, unsigned *height);

void drisw_iosurface_set_window_size(Display *dpy, Drawable drawable, unsigned width, unsigned height);

#endif /* DRISW_IOSURFACE_H */
