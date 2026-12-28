/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <stdint.h>

#include "util/macros.h"

#include "../thames_ml.h"
#include "thames_codegen.h"

#define THAMES_DW_TILE_ALIGN 128u
#define THAMES_DW_TILE_GUARD 128u

static unsigned
dw_calc_output_plane_pitch(unsigned plane_pixels)
{
   unsigned pitch = 64u;

   if (plane_pixels < 64u)
      return plane_pixels;

   while (pitch < plane_pixels)
      pitch += 128u;

   return pitch;
}

static bool
dw_choose_chunk_channels(struct thames_operation *operation, unsigned plane_pixels,
                         unsigned padded_width, unsigned tile_budget)
{
   const unsigned channels = operation->ofm.channels;
   unsigned chunk;

   if (padded_width > THAMES_DW_MMA_VECTOR) {
      operation->conv.chunk_channels = 4u;
      return true;
   }

   for (chunk = channels; chunk >= 1u; chunk--) {
      const bool divides = channels % chunk == 0u;
      const uint64_t staged = (uint64_t)chunk * plane_pixels + THAMES_DW_TILE_GUARD;

      if (divides && staged <= tile_budget) {
         operation->conv.chunk_channels = chunk;
         return true;
      }
   }

   return false;
}

bool
thames_dw_schedule(const struct thames_core_info *core_info,
                   struct thames_operation *operation,
                   const struct thames_tensor *input,
                   const struct thames_tensor *output)
{
   struct thames_conv *conv = &operation->conv;
   const unsigned input_plane = input->shape.height * input->shape.width;
   const unsigned output_plane = output->shape.height * output->shape.width;
   const unsigned padded_width = dw_calc_padded_width(operation);
   unsigned input_tile;
   unsigned lead;
   unsigned tile_size;

   assert(conv->window.stride_width == 1u || padded_width <= THAMES_DW_MMA_VECTOR);

   if (!dw_choose_chunk_channels(operation, input_plane, padded_width, core_info->dw_tile_budget))
      return false;

   if (operation->ofm.channels % conv->chunk_channels != 0u) {
      DBG("convolution: depthwise channels %u are not a multiple of the chunk's %u\n",
          operation->ofm.channels, conv->chunk_channels);
      return false;
   }

   conv->output_plane_pitch = dw_calc_output_plane_pitch(output_plane);

   input_tile = input_plane * conv->chunk_channels + THAMES_DW_TILE_GUARD;
   tile_size = ALIGN_POT(input_tile, THAMES_DW_TILE_ALIGN);
   lead = dw_calc_border_top(operation) * operation->ifm.width + dw_calc_border_left(operation);
   conv->tile_lead_in = ALIGN_POT(lead, THAMES_DW_TILE_ALIGN);
   conv->tile.range.size = conv->tile_lead_in + tile_size;

   return true;
}
