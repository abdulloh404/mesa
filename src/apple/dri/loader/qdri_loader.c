/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

#include "qdri_loader.h"

#include <dlfcn.h>
#include <limits.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef QDRI_LIBRARY_PATH
#error "QDRI_LIBRARY_PATH must name libQuartzDRI.dylib"
#endif

static bool
classes_present(void)
{
   return objc_getClass("QDRIRegistry") != NULL;
}

static bool
try_open(const char *path)
{
   return dlopen(path, RTLD_NOW | RTLD_LOCAL) != NULL && classes_present();
}

static bool loaded;

static void
load_once(void)
{
   const char *override = issetugid() ? NULL : getenv("LIBGL_QUARTZDRI_SUPPORT_PATH");
   Dl_info info;
   char path[PATH_MAX];

   if (classes_present()) {
      loaded = true;
      return;
   }

   if (override != NULL && override[0] != '\0' && try_open(override)) {
      loaded = true;
      return;
   }

   /* The library sits next to libGL. */
   if (dladdr((void *) qdri_loader_load, &info) && info.dli_fname != NULL) {
      const char *slash = strrchr(info.dli_fname, '/');

      if (slash != NULL && (size_t) (slash - info.dli_fname) + sizeof("/libQuartzDRI.dylib") < sizeof(path)) {
         memcpy(path, info.dli_fname, (size_t) (slash - info.dli_fname));
         strcpy(path + (slash - info.dli_fname), "/libQuartzDRI.dylib");
         if (try_open(path)) {
            loaded = true;
            return;
         }
      }
   }

   loaded = try_open(QDRI_LIBRARY_PATH);
}

bool
qdri_loader_load(void)
{
   static pthread_once_t once = PTHREAD_ONCE_INIT;

   pthread_once(&once, load_once);
   return loaded;
}
