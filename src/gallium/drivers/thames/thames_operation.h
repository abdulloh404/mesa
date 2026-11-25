/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_OPERATION_H
#define THAMES_OPERATION_H

#include <stdbool.h>
#include <stdint.h>

struct pipe_tensor;

enum thames_layout {
   THAMES_LAYOUT_NHWC,
   THAMES_LAYOUT_NCHW,
};

enum thames_operation_type {
   THAMES_OPERATION_TYPE_ADD,
   THAMES_OPERATION_TYPE_CONV,
   THAMES_OPERATION_TYPE_TO_NCHW,
   THAMES_OPERATION_TYPE_FROM_NCHW,
};

enum thames_region {
   THAMES_REGION_CONSTANTS,
   THAMES_REGION_IO,
   THAMES_REGION_L2,
   THAMES_REGION_AUX,
};

#define THAMES_REGIONS (THAMES_REGION_AUX + 1u)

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

struct thames_window {
   unsigned height;
   unsigned width;
   unsigned stride_height;
   unsigned stride_width;
};

struct thames_padding {
   unsigned top;
   unsigned bottom;
   unsigned left;
   unsigned right;
};

struct thames_coefs {
   const struct pipe_tensor *weights;
   const struct pipe_tensor *bias;

   unsigned weights_offset;
   unsigned bias_offset;
   unsigned scale_offset;
   unsigned shift_offset;
};

struct thames_block {
   struct thames_address_range range;
   bool transferred;
   bool triggered;
   unsigned channel;
   unsigned queued_behind;
   bool group_start;
};

enum conv_walk {
   CONV_WALK_POINTWISE,
   CONV_WALK_WINDOWED,
   CONV_WALK_STRIDED,
};

struct thames_conv {
   bool depthwise;

   struct thames_window window;
   struct thames_padding padding;
   struct thames_coefs coefs;

   struct thames_block panel;

   unsigned tile_lead_in;
   struct thames_block tile;

   unsigned copy_cycle_offset;

   unsigned chunk_channels;

   unsigned output_plane_pitch;

   unsigned coefs_size;

   unsigned taps;

   bool input_is_nhwc;

   enum conv_walk walk;

   unsigned input_banks;
   unsigned channel_groups;

   unsigned panel_pitch;
   unsigned panel_rows;
   unsigned panel_size;
   unsigned panel_slices;

   unsigned chunk_pixels;
   unsigned chunk_rows;
   unsigned full_chunks;
   unsigned remainder_pixels;
   unsigned remainder_rows;

   unsigned tile_pitch;
};

static inline struct thames_address_range
thames_conv_get_tile_data(const struct thames_conv *conv)
{
   struct thames_address_range tile_data = conv->tile.range;

   tile_data.offset += conv->tile_lead_in;
   tile_data.size -= conv->tile_lead_in;

   return tile_data;
}

static inline unsigned
thames_conv_calc_panel_slice_step(const struct thames_conv *conv,
                                  unsigned slices)
{
   return conv->panel_rows / slices * conv->panel_pitch;
}

static inline unsigned
thames_conv_calc_panel_slice_size(const struct thames_conv *conv,
                                  unsigned slices)
{
   const unsigned step = thames_conv_calc_panel_slice_step(conv, slices);

   return conv->panel_size - (slices - 1u) * step;
}

#define ADD_INPUTS 2u

struct thames_add {
   unsigned plane_trips;
   unsigned plane_walk;
   unsigned plane_stride;

   int32_t multiplier[ADD_INPUTS];
   int32_t bias;
};

#define NCHW_RGB_CHANNELS 3u

#define NCHW_RGB_MASKS 4u

struct nchw_side {
   unsigned channel_step;
   unsigned pixel_step;
   unsigned row_step;
   unsigned vector_step;
   unsigned vectors;
};

struct thames_nchw {
   unsigned tile_rows;

   unsigned channel_blocks;
   unsigned row_groups;
   unsigned tiles;

   bool channel_block_clamped;
   bool tile_clamped;

   struct nchw_side source;
   struct nchw_side destination;

   bool masked;

   unsigned row_pitch;
   unsigned plane_stride;
   unsigned final;

   unsigned masks;
   unsigned mask_width[NCHW_RGB_MASKS];
   unsigned mask[NCHW_RGB_CHANNELS][NCHW_RGB_CHANNELS];
};

#define THAMES_MAX_INPUTS 2u

struct thames_operation {
   enum thames_operation_type type;

   unsigned input_idx[THAMES_MAX_INPUTS];
   unsigned input_count;
   unsigned output_idx;

   struct thames_shape ifm;
   struct thames_shape ofm;

   unsigned scratch_size;

   unsigned constants_slot;
   unsigned constants_size;

   unsigned group_calls;

   union {
      struct thames_add add;
      struct thames_conv conv;
      struct thames_nchw nchw;
   };
};

#endif /* THAMES_OPERATION_H */
