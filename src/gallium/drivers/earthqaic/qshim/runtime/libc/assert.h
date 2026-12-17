// Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
// SPDX-License-Identifier: MIT

// Freestanding <assert.h> for the Hexagon device code. The device runtime's
// own assert (libdev/libdev_assert.h) takes precedence where it is included.

#ifndef assert
#ifdef NDEBUG
#define assert(X) ((void)0)
#else
#define assert(X) ((X) ? (void)0 : __builtin_trap())
#endif
#endif
