/*
 * Copyright 2022 LingMan.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdbool.h>
#include <stdio.h>
#include <sys/mman.h>

FILE *stdout_ptr(void);
FILE *stderr_ptr(void);

const char* mesa_version_string(void);

bool rusticl_perfetto_trace_begin(const char *name);
void rusticl_perfetto_trace_end(bool enabled);
