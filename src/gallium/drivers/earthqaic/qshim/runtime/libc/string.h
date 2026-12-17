// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: MIT

// Freestanding <string.h> for the Hexagon device code. Only memset and
// strcpy are implemented (in JitHwDevLib.cpp); the rest is declared for the
// inline helpers in the flatcc headers, which the device code does not call.

#ifndef EARTHQAIC_DEVICE_STRING_H
#define EARTHQAIC_DEVICE_STRING_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void *memset(void *dst, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
char *strcpy(char *dst, const char *src);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);

#ifdef __cplusplus
}
#endif

#endif
