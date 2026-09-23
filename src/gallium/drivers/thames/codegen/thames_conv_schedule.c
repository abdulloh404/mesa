/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>

#include "util/macros.h"

#include "../thames_ml.h"
#include "thames_codegen.h"
#include "thames_conv_priv.h"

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
   conv->tile.range.size = tile_size;

   if (conv->remainder_pixels && !conv_chunk_has_stores(conv, conv->remainder_pixels))
      return false;

   return conv_chunk_has_stores(conv, conv->chunk_pixels);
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

   conv->taps = conv->window.height * conv->window.width * operation->ifm.channels;

   conv->input_banks = DIV_ROUND_UP(conv->taps, THAMES_CONV_BANK_ROWS);
   conv->channel_groups = DIV_ROUND_UP(operation->ofm.channels, THAMES_CONV_BANK_ROWS);

   conv->panel_rows = conv->channel_groups * THAMES_CONV_BANK_ROWS;
   conv->panel_pitch = thames_calc_channel_pitch(conv->taps);
   panel_size = conv->panel_rows * conv->panel_pitch + calc_conv_panel_overread(conv);
   conv->panel_size = ALIGN_POT(panel_size, THAMES_VECTOR_SIZE);

   assert(conv->padding.top == 0u && conv->padding.bottom == 0u);
   assert(conv->padding.left == 0u && conv->padding.right == 0u);
   return schedule_pointwise_chunks(core_info, operation, plane_pixels);
}
