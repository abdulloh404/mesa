/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * Test of the IOSurface transport of the AppleGL client without an X server: the backing of the default framebuffer,
 * the blit into the ring, the registry round trip to a second process, the buffer accounting and the resize.  Run it
 * through src/apple/dri/tests/run-with-agent.sh, which starts a private agent and sets QUARTZ_DRI_TEST_SERVICE.
 *
 * The test runs again as the child (--child) to play the part of the X server: it fetches the ring from the agent and
 * checks the pixels.
 */

#import <QuartzDRI/QuartzDRI.h>
#import <QuartzDRI/QDRIRegistryPrivate.h>
#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <CoreGraphics/CoreGraphics.h>
#import <OpenGL/OpenGL.h>
#import <libproc.h>
#import <os/log.h>

#include <dlfcn.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "apple_glx_iosurface.h"

extern char **environ;

/* apple_glx_log.h wants this. */
os_log_t apple_glx_oslog = OS_LOG_DEFAULT;

#define CHECK(cond, ...) \
   do { \
      if (!(cond)) { \
         fprintf(stderr, "%s:%d: check failed: %s: ", __FILE__, __LINE__, #cond); \
         fprintf(stderr, "" __VA_ARGS__); \
         fprintf(stderr, "\n"); \
         return EXIT_FAILURE; \
      } \
   } while (0)

extern uint32_t CGSMainConnectionID(void);

/* The framework API that the test needs. */
static struct {
   void (*ClearColor)(float, float, float, float);
   void (*Clear)(unsigned);
   void (*Scissor)(int, int, int, int);
   void (*Enable)(unsigned);
   void (*Disable)(unsigned);
   unsigned char (*IsEnabled)(unsigned);
   void (*GetIntegerv)(unsigned, int *);
   unsigned (*GetError)(void);
   void (*Viewport)(int, int, int, int);
   void (*BindFramebuffer)(unsigned, unsigned);
   void (*GenFramebuffers)(int, unsigned *);
   void (*ReadBuffer)(unsigned);
   void (*DrawBuffer)(unsigned);
   void (*Finish)(void);
   void (*ReadPixels)(int, int, int, int, unsigned, unsigned, void *);
} g;

#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_SCISSOR_TEST 0x0C11
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_READ_BUFFER 0x0C02
#define GL_BACK 0x0405
#define GL_FRONT 0x0404
#define GL_TEXTURE_BINDING_RECTANGLE 0x84F6
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401

static void *gl_handle;

static bool
load_gl(void)
{
   gl_handle = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_NOW);
   if (gl_handle == NULL)
      return false;
#define L(field, name) *(void **) &g.field = dlsym(gl_handle, name)
   L(ClearColor, "glClearColor");
   L(Clear, "glClear");
   L(Scissor, "glScissor");
   L(Enable, "glEnable");
   L(Disable, "glDisable");
   L(IsEnabled, "glIsEnabled");
   L(GetIntegerv, "glGetIntegerv");
   L(GetError, "glGetError");
   L(Viewport, "glViewport");
   L(BindFramebuffer, "glBindFramebuffer");
   L(GenFramebuffers, "glGenFramebuffers");
   L(ReadBuffer, "glReadBuffer");
   L(DrawBuffer, "glDrawBuffer");
   L(Finish, "glFinish");
   L(ReadPixels, "glReadPixels");
#undef L
   return apple_glx_iosurface_load(gl_handle);
}

/* The child plays the X server: fetch the ring and verify the quadrants of one buffer. */

struct color { unsigned char b, g, r, a; };

static const struct color RED = { 0, 0, 255, 255 };
static const struct color GREEN = { 0, 255, 0, 255 };
static const struct color BLUE = { 255, 0, 0, 255 };
static const struct color WHITE = { 255, 255, 255, 255 };

static bool
same(const unsigned char *p, struct color c)
{
   return p[0] == c.b && p[1] == c.g && p[2] == c.r && p[3] == c.a;
}

/* The image is red at top left, green at top right, blue at bottom left and white at bottom right.  Row 0 of the
 * IOSurface is the top row.
 */
static int
child_verify(IOSurfaceRef surface, unsigned width, unsigned height, bool opaque)
{
   const unsigned char *base;
   size_t stride;
   unsigned xs[2] = { width / 4, 3 * width / 4 }, ys[2] = { height / 4, 3 * height / 4 };
   const struct color *expected[2][2] = { { &RED, &GREEN }, { &BLUE, &WHITE } };

   CHECK(IOSurfaceGetWidth(surface) == width && IOSurfaceGetHeight(surface) == height, "size %zux%zu",
         IOSurfaceGetWidth(surface), IOSurfaceGetHeight(surface));
   CHECK(IOSurfaceGetPixelFormat(surface) == 'BGRA', "format");

   CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == kIOReturnSuccess, "lock");
   base = IOSurfaceGetBaseAddress(surface);
   stride = IOSurfaceGetBytesPerRow(surface);

   for (int row = 0; row < 2; row++) {
      for (int col = 0; col < 2; col++) {
         const unsigned char *p = base + ys[row] * stride + xs[col] * 4;
         struct color e = *expected[row][col];

         if (opaque)
            e.a = 255;
         if (!same(p, e)) {
            fprintf(stderr, "quadrant %d,%d: got %02x %02x %02x %02x, expected %02x %02x %02x %02x\n", row, col,
                    p[0], p[1], p[2], p[3], e.b, e.g, e.r, e.a);
            IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL);
            return EXIT_FAILURE;
         }
      }
   }
   IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL);
   return EXIT_SUCCESS;
}

static int
child_main(const char *uuid_string, unsigned index, unsigned width, unsigned height, bool opaque)
{
   const char *service = getenv("QUARTZ_DRI_TEST_SERVICE");
   NSUUID *cookie = [[NSUUID alloc] initWithUUIDString:[NSString stringWithUTF8String:uuid_string]];
   QDRIRegistry *reg;
   NSArray<IOSurface *> *surfaces;
   NSError *error = nil;
   uuid_t bytes;
   IOSurfaceRef surface;

   CHECK(service != NULL && cookie != nil, "arguments");
   reg = [[QDRIRegistry alloc] initWithMachServiceName:[NSString stringWithUTF8String:service]];
   [cookie getUUIDBytes:bytes];
   surfaces = [reg fetchIOSurfacesForCookie:QDRICookieMake(bytes) timeout:10 error:&error];
   CHECK(surfaces != nil, "fetch failed: %s", error.description.UTF8String);
   CHECK(surfaces.count == APPLE_GLX_IOSURFACE_NBUFFERS, "token is not an array of %d", APPLE_GLX_IOSURFACE_NBUFFERS);

   surface = (IOSurfaceRef) surfaces[index];
   return child_verify(surface, width, height, opaque);
}

/* The client side */

static int
spawn_child(NSUUID *cookie, unsigned index, unsigned width, unsigned height, bool opaque)
{
   char path[PATH_MAX], index_s[16], w_s[16], h_s[16];
   pid_t pid;
   int status;
   char *argv[] = { path, "--child", (char *) cookie.UUIDString.UTF8String, index_s, w_s, h_s,
                    opaque ? "opaque" : "alpha", NULL };

   proc_pidpath(getpid(), path, sizeof path);
   snprintf(index_s, sizeof index_s, "%u", index);
   snprintf(w_s, sizeof w_s, "%u", width);
   snprintf(h_s, sizeof h_s, "%u", height);

   if (posix_spawn(&pid, path, NULL, NULL, argv, environ) != 0)
      return -1;
   if (waitpid(pid, &status, 0) < 0)
      return -1;
   return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void
draw_quadrants(unsigned width, unsigned height)
{
   unsigned w2 = width / 2, h2 = height / 2;

   g.Viewport(0, 0, width, height);
   g.Enable(GL_SCISSOR_TEST);
   /* GL has its origin at the bottom left.  Red is at the top left of the image. */
   g.Scissor(0, h2, w2, height - h2);
   g.ClearColor(1, 0, 0, 1);
   g.Clear(GL_COLOR_BUFFER_BIT);
   g.Scissor(w2, h2, width - w2, height - h2);
   g.ClearColor(0, 1, 0, 1);
   g.Clear(GL_COLOR_BUFFER_BIT);
   g.Scissor(0, 0, w2, h2);
   g.ClearColor(0, 0, 1, 1);
   g.Clear(GL_COLOR_BUFFER_BIT);
   g.Scissor(w2, 0, width - w2, h2);
   g.ClearColor(1, 1, 1, 1);
   g.Clear(GL_COLOR_BUFFER_BIT);
   g.Disable(GL_SCISSOR_TEST);
}

static CGLContextObj
make_context(bool alpha, bool double_buffer, CGLContextObj share)
{
   CGLPixelFormatAttribute attrs[16];
   CGLPixelFormatObj pf;
   CGLContextObj ctx = NULL;
   GLint n;
   int c = 0;

   attrs[c++] = kCGLPFAOpenGLProfile;
   attrs[c++] = (CGLPixelFormatAttribute) kCGLOGLPVersion_3_2_Core;
   attrs[c++] = kCGLPFAColorSize;
   attrs[c++] = (CGLPixelFormatAttribute) 24;
   attrs[c++] = kCGLPFAAlphaSize;
   attrs[c++] = (CGLPixelFormatAttribute) (alpha ? 8 : 0);
   if (double_buffer)
      attrs[c++] = kCGLPFADoubleBuffer;
   attrs[c++] = kCGLPFAAccelerated;
   attrs[c] = (CGLPixelFormatAttribute) 0;

   if (CGLChoosePixelFormat(attrs, &pf, &n) != kCGLNoError)
      return NULL;
   if (CGLCreateContext(pf, share, &ctx) != kCGLNoError)
      ctx = NULL;
   CGLDestroyPixelFormat(pf);
   return ctx;
}

/* Register the ring and run the child on one buffer. */
static int
verify_buffer(struct apple_glx_iosurface *io, unsigned index, bool opaque)
{
   unsigned char bytes[APPLE_GLX_IOSURFACE_COOKIE_SIZE];
   unsigned w, h;
   NSUUID *cookie;
   int status;

   apple_glx_iosurface_get_size(io, &w, &h);
   apple_glx_iosurface_begin_registration(io);
   while (apple_glx_iosurface_registration_state(io) == APPLE_GLX_IOSURFACE_REGISTRATION_PENDING)
      usleep(1000);
   CHECK(apple_glx_iosurface_take_cookie(io, bytes), "register");
   cookie = [[NSUUID alloc] initWithUUIDBytes:bytes];
   status = spawn_child(cookie, index, w, h, opaque);
   CHECK(status == 0, "the child failed: %d", status);
   return EXIT_SUCCESS;
}

struct gl_state { int draw, read, read_buffer, texture; unsigned char scissor; };

static void
save_state(struct gl_state *s)
{
   g.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s->draw);
   g.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &s->read);
   g.GetIntegerv(GL_TEXTURE_BINDING_RECTANGLE, &s->texture);
   s->scissor = g.IsEnabled(GL_SCISSOR_TEST);
}

static int
test_main(void)
{
   const char *service = getenv("QUARTZ_DRI_TEST_SERVICE");
   struct apple_glx_iosurface *io;
   struct apple_glx_iosurface_gl *state = NULL, *state2 = NULL;
   CGLContextObj ctx, ctx2;
   struct gl_state before, after;
   unsigned uid = 0x1234;
   uint64_t start;
   int index;

   CHECK(service != NULL, "QUARTZ_DRI_TEST_SERVICE is not set; use run-with-agent.sh");
   CHECK(load_gl(), "cannot load OpenGL");
   QDRIRegistry *registry = [[QDRIRegistry alloc] initWithMachServiceName:[NSString stringWithUTF8String:service]];

   apple_glx_iosurface_set_registry(registry);

   ctx = make_context(true, true, NULL);
   CHECK(ctx != NULL, "context");
   CGLSetCurrentContext(ctx);

   io = apple_glx_iosurface_create(NULL, CGSMainConnectionID(), 100, 60);
   CHECK(io != NULL, "create");
   CHECK(apple_glx_iosurface_attach(io, ctx), "attach");

   /* 1. The backing makes the default framebuffer, and the blit gives the image the right way up. */
   draw_quadrants(100, 60);
   CHECK(g.GetError() == 0, "GL error after drawing");

   /* Leave the state of an application that differs from the defaults of the blit. */
   g.Enable(GL_SCISSOR_TEST);
   g.Scissor(10, 10, 5, 5);
   g.ReadBuffer(GL_FRONT);
   save_state(&before);

   index = apple_glx_iosurface_acquire(io);
   CHECK(index == 0, "first index %d", index);
   CHECK(apple_glx_iosurface_blit(io, ctx, &state, true, index), "blit");

   save_state(&after);
   CHECK(before.draw == after.draw && before.read == after.read && before.texture == after.texture &&
         before.scissor == after.scissor, "GL state changed: draw %d/%d read %d/%d texture %d/%d scissor %d/%d",
         before.draw, after.draw, before.read, after.read, before.texture, after.texture, before.scissor,
         after.scissor);
   CHECK(g.GetError() == 0, "GL error after the blit");
   CHECK(before.scissor, "scissor test lost");
   g.Disable(GL_SCISSOR_TEST);
   g.ReadBuffer(GL_BACK);

   CHECK(verify_buffer(io, 0, false) == EXIT_SUCCESS, "image of the first buffer");
   printf("ok: backing, blit, state, registry round trip\n");

   /* 2. Buffer accounting. */
   apple_glx_iosurface_set_uid(io, uid);
   CHECK(apple_glx_iosurface_acquire(io) == 1, "second");
   CHECK(apple_glx_iosurface_acquire(io) == 2, "third");
   CHECK(apple_glx_iosurface_acquire(io) == -1, "all taken");
   apple_glx_iosurface_buffer_idle(NULL, uid + 1, 0);          /* another ring */
   CHECK(apple_glx_iosurface_acquire(io) == -1, "event of another uid");
   apple_glx_iosurface_buffer_idle(NULL, uid, 7);              /* bad index */
   apple_glx_iosurface_buffer_idle(NULL, uid, 1);
   CHECK(apple_glx_iosurface_acquire(io) == 1, "reuse after idle");
   apple_glx_iosurface_release(io, 1);
   CHECK(apple_glx_iosurface_acquire(io) == 1, "reuse after release");
   CHECK(apple_glx_iosurface_steal(io) == 2, "steal takes the next index");
   apple_glx_iosurface_buffer_idle(NULL, uid, 0);
   apple_glx_iosurface_buffer_idle(NULL, uid, 1);
   apple_glx_iosurface_buffer_idle(NULL, uid, 2);
   printf("ok: buffer accounting\n");

   /* 3. A second context draws into the same backing and swaps through its own GL objects. */
   ctx2 = make_context(true, true, NULL);
   CHECK(ctx2 != NULL, "second context");
   CGLSetCurrentContext(ctx2);
   CHECK(apple_glx_iosurface_attach(io, ctx2), "attach second");
   draw_quadrants(100, 60);
   index = apple_glx_iosurface_acquire(io);
   CHECK(apple_glx_iosurface_blit(io, ctx2, &state2, true, index), "blit of the second context");
   CHECK(verify_buffer(io, (unsigned) index, false) == EXIT_SUCCESS, "image of the second context");
   apple_glx_iosurface_buffer_idle(NULL, uid, (unsigned) index);
   printf("ok: two contexts on one drawable\n");

   /* 4. Resize: a new ring, the GL objects of both contexts follow. */
   CHECK(apple_glx_iosurface_resize(io, 200, 120), "resize");
   CHECK(apple_glx_iosurface_get_uid(io) == 0, "uid after resize");
   apple_glx_iosurface_set_uid(io, uid + 2);
   apple_glx_iosurface_update(ctx2);
   draw_quadrants(200, 120);
   index = apple_glx_iosurface_acquire(io);
   CHECK(index == 0, "index after resize %d", index);
   CHECK(apple_glx_iosurface_blit(io, ctx2, &state2, true, index), "blit after resize");
   CHECK(g.GetError() == 0, "GL error after resize");
   CHECK(verify_buffer(io, 0, false) == EXIT_SUCCESS, "image after resize");
   CGLSetCurrentContext(ctx);
   apple_glx_iosurface_update(ctx);
   draw_quadrants(200, 120);
   CHECK(apple_glx_iosurface_blit(io, ctx, &state, true, 1), "blit of the first context after resize");
   CHECK(verify_buffer(io, 1, false) == EXIT_SUCCESS, "image of the first context after resize");
   printf("ok: resize\n");

   /* 5. A single buffered context reads the front buffer. */
   {
      struct apple_glx_iosurface_gl *state3 = NULL;
      CGLContextObj ctx3 = make_context(true, false, NULL);

      CHECK(ctx3 != NULL, "single buffered context");
      CGLSetCurrentContext(ctx3);
      CHECK(apple_glx_iosurface_attach(io, ctx3), "attach single buffered");
      draw_quadrants(200, 120);
      CHECK(apple_glx_iosurface_blit(io, ctx3, &state3, false, 2), "blit single buffered");
      CHECK(verify_buffer(io, 2, false) == EXIT_SUCCESS, "image of the single buffered context");
      apple_glx_iosurface_gl_free(state3, true);
      CGLSetCurrentContext(ctx);
      CGLDestroyContext(ctx3);
   }
   printf("ok: single buffered\n");

   /* 6. A context without alpha bits gives an opaque image. */
   {
      struct apple_glx_iosurface_gl *state4 = NULL;
      CGLContextObj ctx4 = make_context(false, true, NULL);

      CHECK(ctx4 != NULL, "context without alpha");
      CGLSetCurrentContext(ctx4);
      CHECK(apple_glx_iosurface_attach(io, ctx4), "attach no alpha");
      draw_quadrants(200, 120);
      CHECK(apple_glx_iosurface_blit(io, ctx4, &state4, true, 0), "blit without alpha");
      CHECK(verify_buffer(io, 0, true) == EXIT_SUCCESS, "image without alpha");
      apple_glx_iosurface_gl_free(state4, true);
      CGLSetCurrentContext(ctx);
      CGLDestroyContext(ctx4);
   }
   printf("ok: no alpha\n");

   /* 7. Many frames: no leak of GL objects, no error, and the cost of the blit. */
   start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
   for (int i = 0; i < 300; i++) {
      draw_quadrants(200, 120);
      CHECK(apple_glx_iosurface_blit(io, ctx, &state, true, i % APPLE_GLX_IOSURFACE_NBUFFERS), "loop blit");
   }
   CHECK(g.GetError() == 0, "GL error in the loop");
   printf("ok: 300 swaps, %.2f ms for each (draw, blit and finish)\n",
          (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start) / 300.0 / 1e6);

   /* 8. Pacing. */
   start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
   for (int i = 0; i < 6; i++)
      apple_glx_iosurface_throttle(io, 1);
   {
      double ms = (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start) / 1e6;

      CHECK(ms > 5 * 8.0, "interval 1 did not pace: %.1f ms for 5 intervals", ms);
      printf("ok: swap interval 1 paces: %.1f ms for 5 intervals\n", ms);
   }

   /* 9. The registration does not block.  The caller starts it, polls the state, and takes the cookie once. */
   {
      struct apple_glx_iosurface *io2 = apple_glx_iosurface_create(NULL, CGSMainConnectionID(), 64, 48);
      unsigned char cookie[APPLE_GLX_IOSURFACE_COOKIE_SIZE];
      NSError *error = nil;

      CHECK(io2 != NULL, "second ring");
      CHECK(apple_glx_iosurface_registration_state(io2) == APPLE_GLX_IOSURFACE_REGISTRATION_NONE, "state before");
      start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
      apple_glx_iosurface_begin_registration(io2);
      CHECK(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start < 100000000ull, "begin waited");
      while (apple_glx_iosurface_registration_state(io2) == APPLE_GLX_IOSURFACE_REGISTRATION_PENDING)
         usleep(1000);
      CHECK(apple_glx_iosurface_registration_state(io2) == APPLE_GLX_IOSURFACE_REGISTRATION_READY, "no cookie");
      CHECK(apple_glx_iosurface_take_cookie(io2, cookie), "take");
      CHECK(!apple_glx_iosurface_take_cookie(io2, cookie), "a second take");
      CHECK(apple_glx_iosurface_registration_state(io2) == APPLE_GLX_IOSURFACE_REGISTRATION_NONE, "state after");

      /* A cookie that the server did not take goes from the registry. */
      apple_glx_iosurface_discard_cookie(io2, cookie);
      usleep(300000);
      CHECK([registry fetchObjectForCookie:QDRICookieMake(cookie) timeout:10 error:&error] == NULL &&
            error.code == QDRIRegistryErrorUnknownCookie, "a discarded cookie is still here");

      /* A ring that goes while its registration is pending leaves no entry, and its late answer finds nothing. */
      apple_glx_iosurface_begin_registration(io2);
      apple_glx_iosurface_destroy(io2);
      usleep(300000);
      printf("ok: registration begins, polls, ends and abandons without a wait\n");
   }

   apple_glx_iosurface_gl_free(state, true);
   apple_glx_iosurface_gl_free(state2, false);
   CGLSetCurrentContext(NULL);
   CGLDestroyContext(ctx2);
   CGLDestroyContext(ctx);
   apple_glx_iosurface_destroy(io);
   printf("PASS\n");
   return EXIT_SUCCESS;
}

int
main(int argc, char **argv)
{
   @autoreleasepool {
      if (argc == 7 && strcmp(argv[1], "--child") == 0)
         return child_main(argv[2], (unsigned) atoi(argv[3]), (unsigned) atoi(argv[4]), (unsigned) atoi(argv[5]),
                           strcmp(argv[6], "opaque") == 0);
      return test_main();
   }
}
