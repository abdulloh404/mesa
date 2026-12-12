/*
 * SGI FREE SOFTWARE LICENSE B (Version 2.0, Sept. 18, 2008)
 * Copyright (C) 1991-2000 Silicon Graphics, Inc. All Rights Reserved.
 *
 * SPDX-License-Identifier: SGI-B-2.0
 */

/**
 * \file glxcurrent.c
 * Client-side GLX interface for current context management.
 */

#include <pthread.h>

#include "glxclient.h"
#include "glapi.h"
#include "glx_error.h"

/*
** We setup some dummy structures here so that the API can be used
** even if no context is current.
*/

static GLubyte dummyBuffer[__GLX_BUFFER_LIMIT_SIZE];
/*
** dummyVtable.copy_context and .swap_buffers are set so glXCopyContext / glXSwapBuffers still
** issue the corresponding X protocol request when invoked with no current context (the GLX spec
** does not require a current context for either call).
*/
static const struct glx_context_vtable dummyVtable = {
   .copy_context = __glXCopyContext,
   .swap_buffers = __glXSwapBuffers,
};
/*
** Dummy context used by small commands when there is no current context.
** All the
** gl and glx entry points are designed to operate as nop's when using
** the dummy context structure.
*/
struct glx_context dummyContext = {
   &dummyBuffer[0],
   &dummyBuffer[0],
   &dummyBuffer[0],
   &dummyBuffer[__GLX_BUFFER_LIMIT_SIZE],
   sizeof(dummyBuffer),
   &dummyVtable
};

/*
 * Current context management and locking
 */

pthread_mutex_t __glXmutex = PTHREAD_MUTEX_INITIALIZER;

/**
 * Per-thread GLX context pointer.
 *
 * \c __glXSetCurrentContext is written is such a way that this pointer can
 * \b never be \c NULL.  This is important!  Because of this
 * \c __glXGetCurrentContext can be implemented as trivial macro.
 */
__THREAD_INITIAL_EXEC void *__glX_tls_Context = &dummyContext;

/**
 * Thread-exit destructor for the per-thread GLX context.
 *
 * When a thread exits while a GLX context is still current (e.g.
 * because glXDestroyContext was called on a bound context and the
 * thread then exited without calling glXMakeCurrent(dpy, None, None)),
 * this destructor ensures the context is properly unbound and freed.
 *
 * Without this hook the deferred destruction in MakeContextCurrent
 * never fires because there is no subsequent glXMakeCurrent call,
 * and the zombie struct glx_context leaks.
 *
 * Contexts orphaned by XCloseDisplay on another thread (in_display_list
 * is false) are freed here as well if they are zombies. Their driver
 * resources were already released when the display was closed, so
 * destroying them only frees the client-side struct.
 */
static pthread_key_t __glX_context_key;

static void
__glX_context_key_destroy(void *arg)
{
   struct glx_context *gc = (struct glx_context *) arg;

   if (gc == &dummyContext)
      return;

   __glXLock();
   if (!gc->in_display_list || gc->psc == NULL) {
      /* Display was closed on another thread; driver resources were
       * already released there. Only free the struct if it is a zombie.
       */
      if (gc->xid == None)
         gc->vtable->destroy(gc);
      __glXUnlock();
      return;
   }
   gc->currentDpy = NULL;
   gc->vtable->unbind(gc);
   if (gc->xid == None)
      gc->vtable->destroy(gc);
   __glXUnlock();
}

static pthread_once_t __glX_context_key_once = PTHREAD_ONCE_INIT;

static void
__glX_init_context_key(void)
{
   pthread_key_create(&__glX_context_key, __glX_context_key_destroy);
}

void
__glXSetCurrentContext(struct glx_context * c)
{
   c = (c != NULL) ? c : &dummyContext;
   __glX_tls_Context = c;
   pthread_once(&__glX_context_key_once, __glX_init_context_key);
   pthread_setspecific(__glX_context_key, c);
}

void
__glXSetCurrentContextNull(void)
{
   __glXSetCurrentContext(&dummyContext);
#if defined(GLX_DIRECT_RENDERING)
   _mesa_glapi_set_dispatch(NULL);   /* no-op functions */
   _mesa_glapi_set_context(NULL);
#endif
}

_GLX_PUBLIC GLXContext
glXGetCurrentContext(void)
{
   struct glx_context *cx = __glXGetCurrentContext();

   if (cx == &dummyContext) {
      return NULL;
   }
   else {
      return (GLXContext) cx;
   }
}

_GLX_PUBLIC GLXDrawable
glXGetCurrentDrawable(void)
{
   struct glx_context *gc = __glXGetCurrentContext();
   return gc->currentDrawable;
}

/**
 * Make a particular context current.
 *
 * \note This is in this file so that it can access dummyContext.
 */
static Bool
MakeContextCurrent(Display * dpy, GLXDrawable draw,
                   GLXDrawable read, GLXContext gc_user,
                   int opcode)
{
   struct glx_context *gc = (struct glx_context *) gc_user;
   struct glx_context *oldGC = __glXGetCurrentContext();
   int ret = GL_TRUE;

   /* Make sure that the new context has a nonzero ID.  In the request,
    * a zero context ID is used only to mean that we bind to no current
    * context.
    */
   if ((gc != NULL) && (gc->xid == None)) {
      return GL_FALSE;
   }

   /* can't have only one be 0 */
   if (!!draw != !!read) {
      __glXSendError(dpy, BadMatch, None, opcode, True);
      return False;
   }

   if (oldGC == gc &&
       gc->currentDrawable == draw && gc->currentReadable == read)
      return True;

   __glXLock();

   if (oldGC != &dummyContext) {
      if (!oldGC->in_display_list || oldGC->psc == NULL) {
         /* Display was closed on another thread; driver resources were
          * already released there. Only free the struct if it is a zombie.
          */
         if (oldGC->xid == None)
            oldGC->vtable->destroy(oldGC);
      } else {
         oldGC->vtable->unbind(oldGC);
         oldGC->currentDpy = NULL;

         if (oldGC->xid == None) {
            /* We are switching away from a context that was
             * previously destroyed, so we need to free the memory
             * for the old handle. */
            oldGC->vtable->destroy(oldGC);
         }
      }
   }

   __glXSetCurrentContextNull();

   if (gc) {
      /* GLX spec 3.3: If ctx is current to some other thread, then
       * glXMakeContextCurrent will generate a BadAccess error
       */
      if (gc->currentDpy)
      {
         __glXUnlock();
         __glXSendError(dpy, BadAccess, None, opcode, True);
         return False;
      }
      /* Attempt to bind the context.  We do this before mucking with
       * gc and __glXSetCurrentContext to properly handle our state in
       * case of an error.
       *
       * If an error occurs, set the Null context since we've already
       * blown away our old context.  The caller is responsible for
       * figuring out how to handle setting a valid context.
       */
      /* Reject contexts orphaned by a display close on another thread;
       * their psc points at freed screens.
       */
      if (!gc->in_display_list || gc->psc == NULL) {
         __glXUnlock();
         __glXSendError(dpy, GLXBadContext, None, opcode, False);
         return False;
      }
      if (gc->vtable->bind(gc, draw, read) != Success) {
         ret = GL_FALSE;
      } else {
         gc->currentDpy = dpy;
         gc->currentDrawable = draw;
         gc->currentReadable = read;
         __glXSetCurrentContext(gc);
      }
   }

   __glXUnlock();

   if (!ret)
      __glXSendError(dpy, GLXBadContext, None, opcode, False);

   return ret;
}

_GLX_PUBLIC Bool
glXMakeCurrent(Display * dpy, GLXDrawable draw, GLXContext gc)
{
   return MakeContextCurrent(dpy, draw, draw, gc, X_GLXMakeCurrent);
}

_GLX_PUBLIC Bool
glXMakeContextCurrent(Display *dpy, GLXDrawable d, GLXDrawable r,
                      GLXContext ctx)
{
   return MakeContextCurrent(dpy, d, r, ctx, X_GLXMakeContextCurrent);
}

_GLX_PUBLIC Bool
glXMakeCurrentReadSGI(Display *dpy, GLXDrawable d, GLXDrawable r,
                      GLXContext ctx)
{
   return MakeContextCurrent(dpy, d, r, ctx, X_GLXvop_MakeCurrentReadSGI);
}
