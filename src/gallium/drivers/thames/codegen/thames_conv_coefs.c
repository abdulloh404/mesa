/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "pipe/p_state.h"

#include "../thames_ml.h"
#include "thames_codegen.h"
#include "thames_coefs.h"
#include "thames_conv_priv.h"

static unsigned
conv_calc_weight_index(const struct thames_operation *operation, unsigned channel,
                       unsigned window_row, unsigned window_column,
                       unsigned input_channel)
{
   const unsigned row = channel * operation->conv.window.height + window_row;
   const unsigned column = row * operation->conv.window.width + window_column;

   return column * operation->ifm.channels + input_channel;
}

static unsigned
conv_calc_tap_index(const struct thames_operation *operation, unsigned window_row,
                    unsigned window_column, unsigned input_channel)
{
   const struct thames_conv *conv = &operation->conv;
   const unsigned window_area = conv->window.height * conv->window.width;
   const unsigned window_offset = window_row * conv->window.width + window_column;
   const unsigned row_offset = window_column * operation->ifm.channels + input_channel;
   unsigned tap_index;

   if (conv->input_is_nhwc)
      tap_index = window_row * THAMES_CONV_MMA_VECTOR + row_offset;
   else
      tap_index = input_channel * window_area + window_offset;

   return tap_index;
}

static void
build_panel(struct thames_subgraph *subgraph, const struct thames_operation *operation)
{
   const struct thames_conv *conv = &operation->conv;
   const int8_t *taps = (const int8_t *)conv->coefs.weights->data;
   int8_t *panel = (int8_t *)(subgraph->constants_data + conv->coefs.weights_offset);

   for (unsigned channel = 0; channel < operation->ofm.channels; channel++) {
      int8_t *row = panel + channel * conv->panel_pitch;

      for (unsigned window_row = 0; window_row < conv->window.height; window_row++) {
         for (unsigned window_column = 0; window_column < conv->window.width; window_column++) {
            for (unsigned input_channel = 0; input_channel < operation->ifm.channels; input_channel++) {
               const unsigned source_index =
                  conv_calc_weight_index(operation, channel, window_row, window_column, input_channel);
               const unsigned tap_index =
                  conv_calc_tap_index(operation, window_row, window_column, input_channel);

               row[tap_index] = taps[source_index];
            }
         }
      }
   }
}

static void
build_bias_table(struct thames_subgraph *subgraph,
                 const struct thames_operation *operation,
                 const int32_t *folded_bias)
{
   const struct thames_conv *conv = &operation->conv;
   uint8_t *data = subgraph->constants_data + conv->coefs.bias_offset;
   int32_t *bias_table = (int32_t *)data;

   for (unsigned group = 0; group < conv->channel_groups; group++) {
      const int32_t *source = folded_bias + group * THAMES_CONV_BANK_ROWS;
      int32_t *row = bias_table + group * CONV_BIAS_ROW;

      memcpy(row, source, THAMES_CONV_BANK_ROWS * sizeof(int32_t));
   }
}

static void
build_scale_table(struct thames_subgraph *subgraph,
                  const struct thames_operation *operation,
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
thames_conv_build_coefs(struct thames_subgraph *subgraph,
                        struct thames_operation *operation,
                        const struct thames_tensor *input,
                        const struct thames_tensor *output)
{
   struct thames_conv *conv = &operation->conv;
   const unsigned bias_row_size = CONV_BIAS_ROW * (unsigned)sizeof(int32_t);
   const unsigned bias_table_size = conv->channel_groups * bias_row_size;
   const unsigned scale_table_size = 2u * operation->ofm.channels;
   const int32_t *quantized_bias = (const int32_t *)conv->coefs.bias->data;
   struct thames_channel_requant *requants;
   int32_t *folded_bias;

   assert(conv->coefs.weights->data);
   assert(conv->coefs.weights->zero_point == 0);
   assert(conv->coefs.weights->dims[0] == operation->ofm.channels);
   assert(conv->coefs.weights->dims[3] == operation->ifm.channels);
   assert(conv->coefs.bias->data);
   assert(conv->coefs.bias->type_size == sizeof(int32_t));

   conv->coefs.weights_offset = thames_allocate_constants(subgraph, conv->panel_size, THAMES_VECTOR_SIZE);
   conv->coefs.bias_offset = thames_allocate_constants(subgraph, bias_table_size, THAMES_VECTOR_SIZE);
   conv->coefs.scale_offset = thames_allocate_constants(subgraph, scale_table_size, THAMES_VECTOR_SIZE);
   conv->coefs.shift_offset = conv->coefs.scale_offset + operation->ofm.channels;

   requants = calloc(conv->panel_rows, sizeof(*requants));
   folded_bias = calloc(conv->panel_rows, sizeof(*folded_bias));

   build_panel(subgraph, operation);
   thames_calc_requants(subgraph, requants, operation->ofm.channels, conv->coefs.weights,
                        input, output);

   thames_calc_folded_bias(operation->ofm.channels, quantized_bias,
                           input->zero_point, output->zero_point, input->scale,
                           output->scale, requants, conv->coefs.weights,
                           false, folded_bias);

   build_bias_table(subgraph, operation, folded_bias);
   build_scale_table(subgraph, operation, requants);

   free(requants);
   free(folded_bias);
}
