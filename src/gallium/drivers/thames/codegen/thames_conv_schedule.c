/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>

#include "util/macros.h"

#include "../thames_ml.h"
#include "thames_codegen.h"
#include "thames_conv_priv.h"

static enum conv_walk
conv_choose_walk(const struct thames_operation *operation)
{
   if (operation->conv.window.stride_height != 1u || operation->conv.window.stride_width != 1u)
      return CONV_WALK_STRIDED;

   if (operation->conv.window.height == 1u && operation->conv.window.width == 1u)
      return CONV_WALK_POINTWISE;

   return CONV_WALK_WINDOWED;
}

static unsigned
calc_conv_panel_overread(const struct thames_conv *conv)
{
   const unsigned run = conv->input_banks * THAMES_CONV_MMA_VECTOR;

   if (run > conv->panel_pitch)
      return run - conv->panel_pitch;

   return 0;
}

static unsigned
calc_conv_pointwise_tile_pitch(unsigned plane_pixels, unsigned chunk_pixels)
{
   if (chunk_pixels < plane_pixels)
      return thames_calc_channel_pitch(2u * chunk_pixels);

   return thames_calc_channel_pitch(plane_pixels);
}

static unsigned
calc_conv_pointwise_tile_volume(unsigned input_channels, unsigned plane_pixels,
                                unsigned chunk_pixels)
{
   const unsigned pitch = calc_conv_pointwise_tile_pitch(plane_pixels, chunk_pixels);
   const unsigned last_plane_reach = DIV_ROUND_UP(plane_pixels, chunk_pixels) * chunk_pixels;

   return ALIGN_POT(pitch * (input_channels - 1u) + last_plane_reach, THAMES_CONV_TILE_ALIGN);
}

static unsigned
calc_conv_pointwise_chunk_pixels(unsigned input_channels, unsigned plane_pixels,
                                 unsigned tile_budget)
{
   unsigned top;
   unsigned chunk;

   if (plane_pixels <= THAMES_CONV_BLOCK_PIXELS)
      return plane_pixels;

   top = ((plane_pixels - 1u) / THAMES_CONV_BLOCK_PIXELS) * THAMES_CONV_BLOCK_PIXELS;

   for (chunk = top; chunk >= THAMES_CONV_BLOCK_PIXELS; chunk -= THAMES_CONV_BLOCK_PIXELS) {
      if (calc_conv_pointwise_tile_volume(input_channels, plane_pixels, chunk) < tile_budget)
         break;
   }

   if (chunk < THAMES_CONV_BLOCK_PIXELS)
      return THAMES_CONV_BLOCK_PIXELS;

   if (chunk == top)
      return plane_pixels;

   return chunk;
}

static unsigned
calc_conv_windowed_last_plane_reach(unsigned window_reach, unsigned plane_pixels,
                                    unsigned pitch)
{
   return MAX2(pitch, plane_pixels + window_reach);
}

static unsigned
calc_conv_windowed_tile_volume(unsigned input_channels, unsigned window_reach,
                               unsigned plane_pixels, unsigned pitch)
{
   const unsigned last_plane_reach = calc_conv_windowed_last_plane_reach(window_reach, plane_pixels, pitch);

   return ALIGN_POT(pitch * (input_channels - 1u) + last_plane_reach, THAMES_CONV_TILE_ALIGN);
}

static unsigned
calc_conv_strided_full_chunk_reach(const struct thames_operation *operation,
                                   const struct thames_tensor *input,
                                   unsigned output_height, unsigned rows)
{
   const unsigned input_row_pitch = thames_tensor_get_row_pitch(input);
   const unsigned input_plane = input_row_pitch * input->shape.height;
   const unsigned bottom_reach = operation->conv.window.height - 1u;

   if (rows == output_height)
      return input_plane;

   return (rows * operation->conv.window.stride_height + bottom_reach) * input_row_pitch;
}

static unsigned
calc_conv_strided_tile_volume(unsigned tile_planes, unsigned chunk_reach,
                              unsigned pitch)
{
   const unsigned span = pitch * (tile_planes - 1u) + chunk_reach;

   return ALIGN_POT(span, THAMES_CONV_TILE_ALIGN);
}

static unsigned
calc_conv_strided_chunk_rows(const struct thames_operation *operation,
                             const struct thames_tensor *input,
                             const struct thames_tensor *output,
                             unsigned tile_budget)
{
   const unsigned output_height = output->shape.height;
   const unsigned tile_planes = conv_count_tile_planes(operation);
   unsigned rows;

   for (rows = output_height; rows > 1u; rows--) {
      unsigned chunk_reach;
      unsigned pitch;
      unsigned tile_volume;

      if (rows != output_height && output_height % rows == 0u)
         continue;

      chunk_reach = calc_conv_strided_full_chunk_reach(operation, input, output_height, rows);
      pitch = thames_calc_channel_pitch(chunk_reach);
      tile_volume =
         calc_conv_strided_tile_volume(tile_planes, chunk_reach, pitch);

      if (tile_volume + THAMES_CONV_TILE_GUARD < tile_budget)
         return rows;
   }

   return 1u;
}

static bool
conv_chunk_has_stores(const struct thames_conv *conv, unsigned pixels)
{
   const unsigned stores = conv_calc_chunk_stores(conv, conv_calc_pixel_blocks(pixels));
   const unsigned skipped_stores = conv_choose_skipped_stores(conv->channel_groups);

   if (stores <= skipped_stores) {
      DBG("convolution: chunk of %u pixels has %u stores, not more than the %u skipped\n", pixels,
          stores, skipped_stores);
      return false;
   }

   return true;
}

static bool
schedule_pointwise_chunks(const struct thames_core_info *core_info,
                          struct thames_operation *operation, unsigned plane_pixels)
{
   struct thames_conv *conv = &operation->conv;
   const unsigned tile_budget = core_info->conv_tile_budget;
   unsigned tile_volume;
   unsigned tile_size;

   conv->chunk_pixels = calc_conv_pointwise_chunk_pixels(operation->ifm.channels, plane_pixels, tile_budget);
   conv->full_chunks = plane_pixels / conv->chunk_pixels;
   conv->remainder_pixels = plane_pixels % conv->chunk_pixels;
   assert(conv->full_chunks >= 1u);

   tile_volume = calc_conv_pointwise_tile_volume(operation->ifm.channels, plane_pixels, conv->chunk_pixels);
   conv->tile_pitch = calc_conv_pointwise_tile_pitch(plane_pixels, conv->chunk_pixels);
   tile_size = tile_volume + THAMES_CONV_TILE_GUARD;
   conv->tile.range.size = conv->tile_lead_in + tile_size;

   if (conv->remainder_pixels && !conv_chunk_has_stores(conv, conv->remainder_pixels))
      return false;

   return conv_chunk_has_stores(conv, conv->chunk_pixels);
}

static bool
schedule_windowed_chunks(const struct thames_core_info *core_info,
                         struct thames_operation *operation, unsigned window_reach,
                         unsigned plane_pixels)
{
   struct thames_conv *conv = &operation->conv;
   unsigned tile_volume;
   unsigned tile_size;

   conv->chunk_pixels = plane_pixels;
   conv->full_chunks = 1u;
   conv->remainder_pixels = 0u;

   conv->tile_pitch = thames_calc_channel_pitch(plane_pixels);

   tile_volume = calc_conv_windowed_tile_volume(operation->ifm.channels, window_reach, plane_pixels, conv->tile_pitch);
   tile_size = tile_volume + THAMES_CONV_TILE_GUARD;

   conv->tile_lead_in = ALIGN_POT(window_reach, THAMES_CONV_TILE_ALIGN);
   conv->tile.range.size = conv->tile_lead_in + tile_size;

   if (!conv_chunk_has_stores(conv, plane_pixels))
      return false;

   return tile_volume < core_info->conv_tile_budget;
}

static bool
schedule_strided_chunks(const struct thames_core_info *core_info,
                        struct thames_operation *operation,
                        const struct thames_tensor *input,
                        const struct thames_tensor *output)
{
   struct thames_conv *conv = &operation->conv;
   const unsigned tile_budget = core_info->conv_tile_budget;
   const unsigned output_height = output->shape.height;
   const unsigned tile_planes = conv_count_tile_planes(operation);
   unsigned chunk_reach;
   unsigned tile_volume;
   unsigned tile_size;

   conv->chunk_rows = calc_conv_strided_chunk_rows(operation, input, output, tile_budget);
   conv->full_chunks = output_height / conv->chunk_rows;
   conv->remainder_rows = output_height % conv->chunk_rows;

   assert(conv->remainder_rows != 0u || conv->full_chunks == 1u);

   chunk_reach =
      calc_conv_strided_full_chunk_reach(operation, input, output_height, conv->chunk_rows);
   conv->tile_pitch = thames_calc_channel_pitch(chunk_reach);

   tile_volume = calc_conv_strided_tile_volume(tile_planes, chunk_reach,
                                               conv->tile_pitch);
   tile_size = tile_volume + THAMES_CONV_TILE_GUARD;
   conv->tile.range.size = conv->tile_lead_in + tile_size;

   return tile_size < tile_budget;
}

bool
thames_conv_schedule(const struct thames_core_info *core_info,
                     struct thames_operation *operation,
                     const struct thames_tensor *input,
                     const struct thames_tensor *output)
{
   struct thames_conv *conv = &operation->conv;
   const unsigned plane_pixels = output->shape.height * output->shape.width;
   unsigned panel_size;

   conv->walk = conv_choose_walk(operation);

   if (conv->input_is_nhwc)
      conv->taps = conv->window.height * THAMES_CONV_MMA_VECTOR;
   else
      conv->taps = conv->window.height * conv->window.width * operation->ifm.channels;

   conv->input_banks = DIV_ROUND_UP(conv->taps, THAMES_CONV_BANK_ROWS);
   conv->channel_groups = DIV_ROUND_UP(operation->ofm.channels, THAMES_CONV_BANK_ROWS);

   conv->panel_rows = conv->channel_groups * THAMES_CONV_BANK_ROWS;
   conv->panel_pitch = thames_calc_channel_pitch(conv->taps);
   panel_size = conv->panel_rows * conv->panel_pitch + calc_conv_panel_overread(conv);
   conv->panel_size = ALIGN_POT(panel_size, THAMES_VECTOR_SIZE);

   switch (conv->walk) {
   case CONV_WALK_POINTWISE:
      assert(conv->padding.top == 0u && conv->padding.bottom == 0u);
      assert(conv->padding.left == 0u && conv->padding.right == 0u);
      return schedule_pointwise_chunks(core_info, operation, plane_pixels);

   case CONV_WALK_WINDOWED: {
      const unsigned row_pitch = thames_tensor_get_row_pitch(input);
      const unsigned window_reach = conv_calc_window_reach(operation, row_pitch);

      assert(conv->padding.top == 1u && conv->padding.bottom == 1u);
      assert(conv->padding.left == 1u && conv->padding.right == 1u);
      return schedule_windowed_chunks(core_info, operation, window_reach, plane_pixels);
   }

   case CONV_WALK_STRIDED:
      assert(operation->ofm.channels % THAMES_CONV_MMA_VECTOR == 0u);
      assert(conv->padding.top == 0u);
      assert(conv->padding.left == 0u);
      return schedule_strided_chunks(core_info, operation, input, output);
   }

   UNREACHABLE("Unknown conv walk");
}
