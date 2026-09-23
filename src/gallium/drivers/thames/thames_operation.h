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

enum thames_operation_type {
   THAMES_OPERATION_TYPE_TO_NCHW,
   THAMES_OPERATION_TYPE_FROM_NCHW,
};

enum thames_region {
   THAMES_REGION_CONSTANTS,
   THAMES_REGION_IO,
   THAMES_REGION_L2,
};

struct thames_address_range {
   enum thames_region region;
   unsigned offset;
   unsigned size;
};

static inline bool
thames_address_range_is_in_l2(const struct thames_address_range *address_range)
{
   return address_range->region == THAMES_REGION_L2;
}

static inline unsigned
thames_address_range_get_end(const struct thames_address_range *address_range)
{
   return address_range->offset + address_range->size;
}

struct thames_shape {
   unsigned height;
   unsigned width;
   unsigned channels;
};

struct thames_tensor {
   unsigned index;

   struct thames_address_range address_range;

   struct thames_shape shape;

   enum thames_layout layout;

   int zero_point;
   float scale;

   bool is_external_output;
};

#define THAMES_MAX_INPUTS 2u

struct thames_operation {
   enum thames_operation_type type;

   unsigned input_idx[THAMES_MAX_INPUTS];
   unsigned input_count;
   unsigned output_idx;

   unsigned scratch_size;
};

#endif /* THAMES_OPERATION_H */
