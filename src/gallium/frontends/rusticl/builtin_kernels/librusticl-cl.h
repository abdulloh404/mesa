/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its susidiaries.
 * SPDX-License-Identifier: MIT
 */

#ifdef cl_qcom_bitreverse
uint qcom_bitreverse(uint value);
#endif

#ifdef cl_qcom_dot_product8
int qcom_udot8_acc(uint p0, uint p1, int acc);
int qcom_dot8_acc(uint p0, uint p1, int acc);
#endif
