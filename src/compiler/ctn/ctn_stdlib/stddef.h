/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

/* This is meaningless since ctn sources never get compiled to the host, but this
 * makes the usual C static analyzers less confused when looking at ctn-compiled
 * shaders.
 */
#ifndef C_TO_NIR

#define nir_global
#define nir_temp

#define nir_shared extern
#define nir_push_const extern
#define nir_constant extern

#endif

#define NULL ((void *)0ull)

typedef unsigned long size_t;
typedef unsigned long max_align_t;
typedef long ptrdiff_t;

#define true ((bool)1)
#define false ((bool)0)

__any __bitcast_uint(__any src);
__any __bitcast_float(__any src);
