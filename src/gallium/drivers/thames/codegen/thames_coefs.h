/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_COEFS_H
#define THAMES_COEFS_H

#include <stdbool.h>
#include <stdint.h>

struct pipe_tensor;
struct thames_subgraph;
struct thames_tensor;

struct thames_channel_requant {
   uint8_t scale;
   uint8_t shift;
   float weight_scale;
};

void thames_calc_lowest_terms(double ratio, unsigned max_shift, uint8_t *scale,
                              uint8_t *shift);

void thames_calc_requants(const struct thames_subgraph *subgraph,
                          struct thames_channel_requant *requants,
                          unsigned channels, const struct pipe_tensor *weights,
                          const struct thames_tensor *input,
                          const struct thames_tensor *output);

int32_t thames_calc_weight_sum(const struct pipe_tensor *weights, bool depthwise,
                               unsigned channel);

double thames_calc_channel_folded_bias(int32_t quantized_bias,
                                       int input_zero_point,
                                       int output_zero_point,
                                       float input_scale, float output_scale,
                                       float weight_scale, int32_t weight_sum);

void thames_calc_folded_bias(unsigned channels, const int32_t *quantized_bias,
                             int input_zero_point, int output_zero_point,
                             float input_scale, float output_scale,
                             const struct thames_channel_requant *requants,
                             const struct pipe_tensor *weights, bool depthwise,
                             int32_t *folded_bias);

#endif /* THAMES_COEFS_H */
