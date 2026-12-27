/*
 * Copyright 2026 Nilton Perim Neto
 * SPDX-License-Identifier: MIT
 */

#ifndef KK_POLYGON_H
#define KK_POLYGON_H

#include "compiler/libcl/libcl.h"

#define KK_MAX_VIEWPORTS 16

/* Per-draw rasterizer state shared by the host and polygon point shader. */
struct kk_polygon_params {
   /* 1 / |width| and 1 / |height| */
   float viewport_inv_size[KK_MAX_VIEWPORTS][2];
   /* minDepth and maxDepth - minDepth */
   float viewport_depth[KK_MAX_VIEWPORTS][2];
   /* Constant factor, slope factor, clamp and depth resolution.
    * The first three are zero when disabled. Floating-point depth uses a
    * zero resolution here because its resolution varies per triangle.
    */
   float depth_bias[4];
   /* Keep in-range vertices inside the depth clip volume after bias. */
   uint32_t clip_z;
};

static_assert(sizeof(struct kk_polygon_params) ==
                 (4 * KK_MAX_VIEWPORTS + 5) * 4,
              "Unexpected padding in polygon parameters");

#endif /* KK_POLYGON_H */
