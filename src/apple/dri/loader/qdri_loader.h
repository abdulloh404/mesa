/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * The loader of libQuartzDRI.dylib for the OpenGL clients of the X server (libGL).  libGL loads the library at run
 * time, so it still works where the library is absent.  Both clients, AppleGL and zink, call this one loader.  The
 * classes of the library are looked up by name once the call returned true.
 */

#ifndef QDRI_LOADER_H
#define QDRI_LOADER_H

#include <stdbool.h>

/* Load the library once and return true if the classes of it are present.  A library that is linked into the process
 * counts.  The search order is the file named by LIBGL_QUARTZDRI_SUPPORT_PATH (not for a process that has raised
 * privileges), the directory of the library that holds this code, and the install path of the build.  Any thread can
 * call it.  The result does not prove that the daemon runs. */
bool qdri_loader_load(void);

#endif /* QDRI_LOADER_H */
