/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <math.h>

#include "util/macros.h"

#include "thames_codegen.h"

#define ADD_FRACTION_BITS  16u
#define ADD_FACTOR_UNITY   (1 << (ADD_FRACTION_BITS / 2))
#define ADD_ROUNDING_STEP  4
#define ADD_ROUNDING_SCALE ((1 << ADD_FRACTION_BITS) / ADD_ROUNDING_STEP)

static int32_t
calc_stepped_quotient(double real, int32_t m2)
{
   return ADD_ROUNDING_STEP * (int32_t)round(ADD_ROUNDING_SCALE * real / (double)m2);
}

static unsigned
choose_fine_input(const double scale[ADD_INPUTS])
{
   if (scale[0] < scale[1])
      return 0;

   return 1;
}

static bool
calc_factors_in_range(double fine_scale, double coarse_scale, double output_scale, int32_t *m1,
                      int32_t *m2)
{
   *m2 = (int32_t)round(ADD_FACTOR_UNITY * coarse_scale / output_scale);
   if (*m2 < ADD_FACTOR_UNITY / 2 || *m2 > ADD_FACTOR_UNITY - 1)
      return false;

   *m1 = calc_stepped_quotient(fine_scale / output_scale, *m2);
   if (*m1 < 1 || *m1 > ADD_FACTOR_UNITY - 1)
      return false;

   return true;
}

void
thames_add_calc_quant(struct thames_add *add,
                      const struct thames_tensor *input0,
                      const struct thames_tensor *input1,
                      const struct thames_tensor *output)
{
   const double scale[ADD_INPUTS] = {input0->scale, input1->scale};
   const int zero_point[ADD_INPUTS] = {input0->zero_point, input1->zero_point};
   const double output_scale = output->scale;
   double fine_bias, coarse_bias, bias;
   unsigned fine_input, coarse_input;
   int32_t m1, m2;
   ASSERTED bool factors_in_range;

   assert(scale[0] > 0.0 && scale[1] > 0.0 && output_scale > 0.0);

   fine_input = choose_fine_input(scale);
   coarse_input = 1 - fine_input;

   factors_in_range =
      calc_factors_in_range(scale[fine_input], scale[coarse_input], output_scale, &m1, &m2);
   assert(factors_in_range);

   fine_bias = (double)zero_point[fine_input] * scale[fine_input] / output_scale;
   coarse_bias = (double)zero_point[coarse_input] * scale[coarse_input] / output_scale;
   bias = (double)output->zero_point - fine_bias - coarse_bias;

   add->multiplier[fine_input] = m1 * m2;
   add->multiplier[coarse_input] = ADD_FACTOR_UNITY * m2;
   add->bias = calc_stepped_quotient(bias, m2) * m2;
}
