/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its susidiaries.
 * SPDX-License-Identifier: MIT
 */

#include "librusticl-cl.h"
#include "nir_builder.cl"

uint qcom_bitreverse(uint value)
{
   return bit_reverse(value);
}
