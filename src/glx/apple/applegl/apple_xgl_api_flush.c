/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * A single buffered context has no swap.  Its application calls glFlush or glFinish to show the frame, so these
 * calls present the frame when the drawable uses the IOSurface transport.
 */

#include "glxclient.h"
#include "apple_glx_context.h"
#include "apple_xgl_api.h"
#include "glapi.h"
#include "dispatch.h"

extern struct _glapi_table * __ogl_framework_api;

static void
presented(void)
{
   struct glx_context *gc = __glXGetCurrentContext();

   if (gc != &dummyContext && gc->driContext)
      apple_glx_context_flushed(glXGetCurrentDisplay(), gc->driContext);
}

void
__applegl_glFlush(void)
{
   CALL_Flush(__ogl_framework_api, ());
   presented();
}

void
__applegl_glFinish(void)
{
   CALL_Finish(__ogl_framework_api, ());
   presented();
}
