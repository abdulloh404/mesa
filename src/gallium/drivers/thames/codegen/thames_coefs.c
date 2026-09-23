/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <math.h>

#include "pipe/p_state.h"

#include "../thames_ml.h"
#include "thames_coefs.h"

static long
thames_calc_scale_and_shift(double ratio, unsigned max_shift, unsigned *shift)
{
   unsigned shift_bits = 0;
   double scaled = ratio;

   while (shift_bits < max_shift && lround(scaled * 2.0) <= UINT8_MAX) {
      scaled *= 2.0;
      shift_bits++;
   }

   *shift = shift_bits;

   return lround(scaled);
}

void
thames_calc_lowest_terms(double ratio, unsigned max_shift, uint8_t *scale,
                         uint8_t *shift)
{
   unsigned shift_bits;
   long scaled = thames_calc_scale_and_shift(ratio, max_shift, &shift_bits);

   assert(scaled >= 1 && scaled <= UINT8_MAX);

   while (shift_bits > 0u && scaled > 0 && (scaled & 1l) == 0l) {
      scaled >>= 1;
      shift_bits--;
   }

   *scale = (uint8_t)scaled;
   *shift = (uint8_t)shift_bits;
}

void
thames_calc_requants(const struct thames_subgraph *subgraph,
                     struct thames_channel_requant *requants, unsigned channels,
                     const struct pipe_tensor *weights,
                     const struct thames_tensor *input,
                     const struct thames_tensor *output)
{
   const unsigned max_shift = thames_subgraph_get_core_info(subgraph)->max_shift;

   for (unsigned channel = 0; channel < channels; channel++) {
      struct thames_channel_requant *requant = &requants[channel];
      double weight_scale;
      double ratio;

      if (weights->scales)
         requant->weight_scale = weights->scales[channel];
      else
         requant->weight_scale = weights->scale;

      weight_scale = requant->weight_scale;
      ratio = (double)input->scale * weight_scale / (double)output->scale;
      thames_calc_lowest_terms(ratio, max_shift, &requant->scale, &requant->shift);
   }
}

int32_t
thames_calc_weight_sum(const struct pipe_tensor *weights, bool depthwise,
                       unsigned channel)
{
   const int8_t *taps = (const int8_t *)weights->data;
   const unsigned window = weights->dims[1] * weights->dims[2];
   const unsigned channel_taps = window * weights->dims[3];
   int32_t sum = 0;

   if (!taps)
      return 0;

   if (depthwise) {
      for (unsigned tap = 0; tap < window; tap++)
         sum += taps[tap * weights->dims[3] + channel];
   } else {
      for (unsigned tap = 0; tap < channel_taps; tap++)
         sum += taps[channel * channel_taps + tap];
   }

   return sum;
}

double
thames_calc_channel_folded_bias(int32_t quantized_bias, int input_zero_point,
                                int output_zero_point, float input_scale,
                                float output_scale, float weight_scale,
                                int32_t weight_sum)
{
   const double output_offset = (double)output_zero_point * (double)output_scale;
   const double bias_scale = (double)input_scale * (double)weight_scale;
   const double real_bias = (double)quantized_bias * bias_scale;
   const double input_offset = (double)input_zero_point * (double)weight_sum;

   return round((real_bias + output_offset) / bias_scale) - input_offset;
}

void
thames_calc_folded_bias(unsigned channels, const int32_t *quantized_bias,
                        int input_zero_point, int output_zero_point,
                        float input_scale, float output_scale,
                        const struct thames_channel_requant *requants,
                        const struct pipe_tensor *weights, bool depthwise,
                        int32_t *folded_bias)
{
   for (unsigned channel = 0; channel < channels; channel++) {
      folded_bias[channel] = (int32_t)
         thames_calc_channel_folded_bias(quantized_bias[channel], input_zero_point,
                                         output_zero_point, input_scale,
                                         output_scale,
                                         requants[channel].weight_scale,
                                         thames_calc_weight_sum(weights, depthwise,
                                                                channel));
   }
}
