/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "limits.h"

#ifndef CTN_STDINT_H
#define CTN_STDINT_H

typedef char int8_t;
typedef short int16_t;
typedef int int32_t;
typedef long int64_t;

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;

typedef long intmax_t;
typedef unsigned long uintmax_t;

typedef long intptr_t;
typedef unsigned long uintptr_t;

typedef unsigned long size_t;

typedef half float16_t;

#define UINT64_C(c)	c##UL
#define UINT32_C(c)	c##U

#endif
