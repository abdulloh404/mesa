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

int qcom_udot8_acc(uint p0, uint p1, int acc)
{
   return add_sat((int)dot_4x8packed_uu_uint(p0, p1), acc);
}

int qcom_dot8_acc(uint p0, uint p1, int acc)
{
   return dot_acc_sat_4x8packed_su_int(p0, p1, acc);
}

float qcom_mad32_bf16(ushort s0, ushort s1, float s2)
{
   // OpBFloat16MulAddQCOM
   float result;
   nir_bffmad_mixed_ir3(&result, s0, s1, s2);
   return result;
}
