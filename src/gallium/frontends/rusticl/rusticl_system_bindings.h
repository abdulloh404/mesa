/*
 * Copyright 2022 LingMan.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#ifndef _WIN32
#include <sys/mman.h>
#endif

FILE *stdout_ptr(void);
FILE *stderr_ptr(void);

const char* mesa_version_string(void);
