/*
 * Copyright 2026 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#pragma once

/* The LD_ATTR instruction requires the instance ID to be uniform across
 * groups of 4 invocations. The HW VS satisfies this by padding the vertex
 * count out to the next multiple of 4, so we are doing the same thing with
 * the SW VS.
 */
#define POLY_SW_VS_INSTANCE_ALIGN 4

#include "poly/geometry.h"
