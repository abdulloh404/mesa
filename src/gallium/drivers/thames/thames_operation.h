/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_OPERATION_H
#define THAMES_OPERATION_H

#include <stdbool.h>

enum thames_layout {
   THAMES_LAYOUT_NHWC,
   THAMES_LAYOUT_NCHW,
};

struct thames_shape {
   unsigned height;
   unsigned width;
   unsigned channels;
};

struct thames_tensor {
   unsigned index;

   struct thames_shape shape;

   enum thames_layout layout;

   int zero_point;
   float scale;

   bool is_external_output;
};

#endif /* THAMES_OPERATION_H */
