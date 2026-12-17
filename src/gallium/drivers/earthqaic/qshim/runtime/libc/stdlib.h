// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: MIT

// Freestanding <stdlib.h> for the Hexagon device code. There is no device
// heap: these are only declared for the inline allocation helpers in the
// flatcc headers, which the device code does not call.

#ifndef EARTHQAIC_DEVICE_STDLIB_H
#define EARTHQAIC_DEVICE_STDLIB_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void *malloc(size_t size);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t size);
void free(void *p);
void abort(void);

#ifdef __cplusplus
}
#endif

#endif
