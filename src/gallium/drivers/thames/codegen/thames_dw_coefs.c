/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "pipe/p_state.h"

#include "../thames_device.h"
#include "../thames_ml.h"
#include "thames_codegen.h"
#include "thames_coefs.h"
#include "thames_dw_priv.h"

static unsigned
dw_calc_weight_index(const struct thames_operation *operation, unsigned kernel_row,
                     unsigned kernel_column, unsigned channel)
{
   const unsigned tap = kernel_row * operation->conv.window.width + kernel_column;

   return tap * operation->ofm.channels + channel;
}

static void
build_channel_panel(int8_t *panel, const int8_t *taps,
                    const struct thames_operation *operation, unsigned channel)
{
   const unsigned window_height = operation->conv.window.height;
   const unsigned window_width = operation->conv.window.width;
   const unsigned window_area = window_height * window_width;

   for (unsigned rotation_step = 0; rotation_step < window_height; rotation_step++) {
      const unsigned row_base = rotation_step * window_area;

      for (unsigned panel_row = 0; panel_row < window_height; panel_row++) {
         const unsigned rotated = window_height - rotation_step + panel_row;
         const unsigned kernel_row = rotated % window_height;
         const unsigned tap_base = row_base + panel_row * window_width;

         for (unsigned column = 0; column < window_width; column++) {
            const unsigned source =
               dw_calc_weight_index(operation, kernel_row, column, channel);

            panel[tap_base + column] = taps[source];
         }
      }
   }
}

static void
build_panel(struct thames_subgraph *subgraph, const struct thames_operation *operation)
{
   const int8_t *taps = (const int8_t *)operation->conv.coefs.weights->data;
   int8_t *panel = (int8_t *)(subgraph->constants_data + operation->conv.coefs.weights_offset);
   const unsigned channel_stride = dw_calc_channel_panel_size(operation);

   for (unsigned channel = 0; channel < operation->ofm.channels; channel++)
      build_channel_panel(panel + channel * channel_stride, taps, operation, channel);
}

static void
build_bias_table(struct thames_subgraph *subgraph, const struct thames_operation *operation,
                 const int32_t *folded_bias)
{
   int32_t *bias = (int32_t *)(subgraph->constants_data + operation->conv.coefs.bias_offset);

   memcpy(bias, folded_bias, operation->ofm.channels * sizeof(int32_t));
}

static void
build_scale_table(struct thames_subgraph *subgraph, const struct thames_operation *operation,
                  const struct thames_channel_requant *requants)
{
   uint8_t *scales = subgraph->constants_data + operation->conv.coefs.scale_offset;
   uint8_t *shifts = subgraph->constants_data + operation->conv.coefs.shift_offset;

   for (unsigned channel = 0; channel < operation->ofm.channels; channel++) {
      scales[channel] = requants[channel].scale;
      shifts[channel] = requants[channel].shift;
   }
}

void
thames_dw_build_coefs(struct thames_subgraph *subgraph, struct thames_operation *operation,
                      const struct thames_tensor *input,
                      const struct thames_tensor *output)
{
   struct thames_conv *conv = &operation->conv;
   const unsigned panel_size = dw_calc_channel_panel_size(operation);
   const unsigned weights_size = operation->ofm.channels * panel_size;
   const unsigned bias_size = operation->ofm.channels * (unsigned)sizeof(int32_t);
   const int32_t *quantized_bias = (const int32_t *)conv->coefs.bias->data;
   struct thames_channel_requant *requants;
   int32_t *folded_bias;

   assert(conv->coefs.weights->data);
   assert(conv->coefs.weights->zero_point == 0);
   assert(conv->coefs.weights->dims[3] == operation->ofm.channels);
   assert(conv->coefs.bias->data);
   assert(conv->coefs.bias->type_size == sizeof(int32_t));

   conv->coefs.weights_offset = thames_allocate_constants(subgraph, weights_size, THAMES_VECTOR_SIZE);
   conv->coefs.bias_offset = thames_allocate_constants(subgraph, bias_size, THAMES_VECTOR_SIZE);
   conv->coefs.scale_offset = thames_allocate_constants(subgraph, operation->ofm.channels, THAMES_VECTOR_SIZE);
   conv->coefs.shift_offset = thames_allocate_constants(subgraph, operation->ofm.channels, THAMES_VECTOR_SIZE);
   conv->coefs_size = subgraph->constants_size - conv->coefs.weights_offset;

   requants = calloc(operation->ofm.channels, sizeof(*requants));
   folded_bias = calloc(operation->ofm.channels, sizeof(*folded_bias));

   build_panel(subgraph, operation);
   thames_calc_requants(subgraph, requants, operation->ofm.channels, conv->coefs.weights, input,
                        output);

   thames_calc_folded_bias(operation->ofm.channels, quantized_bias, input->zero_point,
                           output->zero_point, input->scale, output->scale,
                           requants, conv->coefs.weights, true, folded_bias);

   build_bias_table(subgraph, operation, folded_bias);
   build_scale_table(subgraph, operation, requants);

   free(requants);
   free(folded_bias);
}
