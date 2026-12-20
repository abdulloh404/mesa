/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * The IOSurface transport of the AppleGL (CGL) client.  A drawable that uses it renders into the default
 * framebuffer of a CGL context, as before.  A private CGS window, which no one orders onto the screen, backs that
 * framebuffer, because CGL cannot use an IOSurface as its default framebuffer.  At each swap the client blits the
 * default framebuffer into one IOSurface of a ring and tells the X server to copy it into the window.
 *
 * This file does not use Xlib.  apple_glx_surface.c holds the protocol part.  The ring and its registration are in
 * libQuartzDRI (QDRIRing), which this file loads at run time.
 */

#ifndef APPLE_GLX_IOSURFACE_H
#define APPLE_GLX_IOSURFACE_H

#include <stdbool.h>
#include <stdint.h>
#include <OpenGL/CGLTypes.h>

#define APPLE_GLX_IOSURFACE_NBUFFERS 3
#define APPLE_GLX_IOSURFACE_COOKIE_SIZE 16

struct apple_glx_iosurface;
struct apple_glx_iosurface_gl;

/* Resolve the OpenGL entry points from the handle of the OpenGL framework.  The client calls the framework and not
 * the dispatch table of libGL, so that its own calls do not reach the hooks of libGL.  Return false if one is missing.
 */
bool apple_glx_iosurface_load(void *gl_handle);

/* Use this registry client instead of the shared one.  For tests.  registry is a QDRIRegistry. */
void apple_glx_iosurface_set_registry(void *registry);

/* Return true if libQuartzDRI.dylib can load.  This does not prove that the agent runs.
 * a registration proves it.
 */
bool apple_glx_iosurface_registry_available(void);

/* Create the backing and the ring for a drawable of this size.  cid is the CGS connection.  owner is the pointer that
 * the events of the server carry again, the Display of the drawable.  Return NULL on failure. */
struct apple_glx_iosurface *apple_glx_iosurface_create(const void *owner, uint32_t cid, unsigned width,
                                                       unsigned height);

/* The server must not use the ring after this call.  Contexts must not use the backing. */
void apple_glx_iosurface_destroy(struct apple_glx_iosurface *io);

/* Make the backing the drawable of the context. */
bool apple_glx_iosurface_attach(struct apple_glx_iosurface *io, CGLContextObj ctx);

/* Tell a context to take the new size of the backing. */
void apple_glx_iosurface_update(CGLContextObj ctx);

/* Replace the ring and resize the backing.  The old ring stays valid until this call succeeds.  The caller must
 * register the new ring again.  Return false on failure.
 */
bool apple_glx_iosurface_resize(struct apple_glx_iosurface *io, unsigned width, unsigned height);

void apple_glx_iosurface_get_size(const struct apple_glx_iosurface *io, unsigned *width, unsigned *height);

/* Register the ring with the agent without blocking, because the callers hold the lock of GLX.  Poll the state later,
 * from a call that may send X requests.  The ring registers its buffers for CreateSharedSurface.  The registration ends
 * after a timeout.
 */
enum apple_glx_iosurface_registration {
   APPLE_GLX_IOSURFACE_REGISTRATION_NONE,
   APPLE_GLX_IOSURFACE_REGISTRATION_PENDING,
   APPLE_GLX_IOSURFACE_REGISTRATION_READY,
   APPLE_GLX_IOSURFACE_REGISTRATION_FAILED,
};

void apple_glx_iosurface_begin_registration(struct apple_glx_iosurface *io);

/* The same for a ring that registers a layer for CreateHostedSurface. */
void apple_glx_iosurface_begin_hosted_registration(struct apple_glx_iosurface *io);
enum apple_glx_iosurface_registration apple_glx_iosurface_registration_state(struct apple_glx_iosurface *io);

/* Take the result of the registration.  Return true with the cookie in the state READY.  Return false in the state
 * FAILED (the call logs the error), and in the other states.  Taking ends the registration.
 */
bool apple_glx_iosurface_take_cookie(struct apple_glx_iosurface *io,
                                     unsigned char cookie[APPLE_GLX_IOSURFACE_COOKIE_SIZE]);

/* Tell the registry to drop a cookie that the server did not take. */
void apple_glx_iosurface_discard_cookie(struct apple_glx_iosurface *io,
                                        const unsigned char cookie[APPLE_GLX_IOSURFACE_COOKIE_SIZE]);

/* The uid that the server gave to the ring, or 0 for none.  Events of other uids are not for this ring. */
void apple_glx_iosurface_set_uid(struct apple_glx_iosurface *io, unsigned int uid);
unsigned int apple_glx_iosurface_get_uid(struct apple_glx_iosurface *io);

/* A Changed event for uid carries the window size, or 0 when the server does not know it.  Any thread can call it,
 * also with the display lock held.  Return false if no ring has the uid.  A ring that a resize replaced still takes the
 * events of its old uid, because the server sent them before it saw the new ring.  After a false return, every ring
 * asks the server for the geometry once, in apple_glx_iosurface_take_geometry_wanted().
 */
bool apple_glx_iosurface_note_size(const void *owner, unsigned int uid, unsigned width, unsigned height);

/* A Changed event for uid carries the display that shows the window and the pixel scale of the server.  A hosted layer
 * paces its frames to the display and takes the scale.  Other rings ignore both.  Any thread can call it, also with the
 * display lock held.  The call only records the values.  The next hosted present applies them.
 */
void apple_glx_iosurface_note_display(const void *owner, unsigned int uid, unsigned int display, unsigned int scale);

/* The same for the display of the create reply, when the event came before the ring had its uid. */
void apple_glx_iosurface_set_display(struct apple_glx_iosurface *io, unsigned int display, unsigned int scale);

/* The number of Changed events that the ring has taken. */
uint64_t apple_glx_iosurface_get_events(struct apple_glx_iosurface *io);

/* Return true once if the window size is unknown, so that the caller must read the geometry from the server, and then
 * give the answer to apple_glx_iosurface_set_window_size().
 */
bool apple_glx_iosurface_take_geometry_wanted(struct apple_glx_iosurface *io);
void apple_glx_iosurface_set_window_size(struct apple_glx_iosurface *io, unsigned width, unsigned height);

/* The size of the window as the server reported it last.  The ring has this size, or it must get it. */
void apple_glx_iosurface_get_window_size(struct apple_glx_iosurface *io, unsigned *width, unsigned *height);

/* Hosted layer (AppleDRI 1.3).  The ring then feeds a CAMetalLayer that the window server composites in the X window.
 * The server reads no buffer and sends no BufferIdle event: a buffer comes free when the GPU has copied it.
 */

/* Return true if this system and libQuartzDRI.dylib can host a layer. */
bool apple_glx_iosurface_layer_available(void);

/* Drop the layer when the server did not take it.  Only before the first present. */
void apple_glx_iosurface_unhost_layer(struct apple_glx_iosurface *io);

bool apple_glx_iosurface_is_hosted(const struct apple_glx_iosurface *io);

/* Copy buffer index into the layer.  The GPU work on the buffer must be done.  The buffer stays taken until the copy is
 * done.  Return false if the copy did not start, and then give the buffer back with apple_glx_iosurface_release().
 */
bool apple_glx_iosurface_present_hosted(struct apple_glx_iosurface *io, int index);

/* How long to wait for a BufferIdle event before apple_glx_iosurface_steal(), in milliseconds.  The ring measures how
 * long the server needs for a buffer, so a lost event costs less than a second.  See QDRIRing. */
unsigned apple_glx_iosurface_idle_timeout_ms(struct apple_glx_iosurface *io);

/* Take a buffer that the server does not read.  Return its index, or -1 if the server reads all buffers.  The buffer
 * stays taken until apple_glx_iosurface_buffer_idle() or apple_glx_iosurface_release().
 */
int apple_glx_iosurface_acquire(struct apple_glx_iosurface *io);

/* Like apple_glx_iosurface_acquire(), but wait up to timeout_ms for a buffer to come free.  Return -1 on a timeout. */
int apple_glx_iosurface_acquire_wait(struct apple_glx_iosurface *io, unsigned timeout_ms);

/* Take the oldest buffer although the server did not report it idle. */
int apple_glx_iosurface_steal(struct apple_glx_iosurface *io);

/* Give a taken buffer back when the Present request did not go out. */
void apple_glx_iosurface_release(struct apple_glx_iosurface *io, int index);

/* The BufferIdle event.  Any thread can call it, also with the display lock held. */
void apple_glx_iosurface_buffer_idle(const void *owner, unsigned int uid, unsigned int index);

/* Blit the default framebuffer of the current context into buffer index of the ring, and wait for the GPU.  ctx is
 * the current context.  *state is the GL state of this context for the ring; start it with NULL.  The function leaves
 * the GL state of the application as it was.  double_buffered selects the back buffer as the source.  Return false
 * if the blit failed.
 */
bool apple_glx_iosurface_blit(struct apple_glx_iosurface *io, CGLContextObj ctx, struct apple_glx_iosurface_gl **state,
                              bool double_buffered, int index);

/* Free the state of a context.  Set context_is_current if the context is current, so that the function can delete the
 * GL objects.  The objects of a context that is not current go away with the context.
 */
void apple_glx_iosurface_gl_free(struct apple_glx_iosurface_gl *state, bool context_is_current);

/* Sleep until the swap interval allows the next present.  interval is in refreshes of the main display. */
void apple_glx_iosurface_throttle(struct apple_glx_iosurface *io, int interval);

/* Serialize the use of the ring by one drawable.  Do not call them from a BufferIdle handler. */
void apple_glx_iosurface_lock(struct apple_glx_iosurface *io);
void apple_glx_iosurface_unlock(struct apple_glx_iosurface *io);

#endif /* APPLE_GLX_IOSURFACE_H */
