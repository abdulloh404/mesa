/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_NCHW_PRIV_H
#define THAMES_NCHW_PRIV_H

#include "thames_codegen.h"

#define NCHW_DELAY_PERMUTE 3u

#define NCHW_CONSTANTS_ALIGN THAMES_VECTOR_SIZE

#define NCHW_VB_BIT(number)  (1u << (number))
#define NCHW_VBM_BIT(number) (1u << (12u + (number)))
#define NCHW_D_BIT(number)   (1u << (19u + (number)))

#define NCHW_STEP(reg, bit, clamped, normal, final)                       \
   do {                                                                   \
      if (!(clamped)) {                                                   \
         EMIT(ADDD_I(D1, reg, (normal), reg));                            \
      } else {                                                            \
         EMIT(ADDD_I_P(PRED_NOT(A5), D1, reg, (normal), reg));            \
         EMIT(ADDD_I_P(PRED(A5), D1, reg, (final), reg));                 \
      }                                                                   \
   } while (0)

#endif /* THAMES_NCHW_PRIV_H */
