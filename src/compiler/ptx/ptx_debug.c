/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "util/u_debug.h"

#include "ptx_private.h"

static const struct debug_named_value ptx_debug_options[] = {
   {"ptx", PTX_DEBUG_PTX, "Print the PTX source being compiled"},
   {"nir", PTX_DEBUG_NIR, "Print the NIR produced by ptx_to_nir"},
   {"dump", PTX_DEBUG_DUMP, "Write every CUDA module and its PTX to $HOME/ptx_dumps_<pid>"},
   {"satfinite", PTX_DEBUG_SATFINITE, "Clamp infinities to the largest finite fp8 value as PTX satfinite does"},
   DEBUG_NAMED_VALUE_END,
};

DEBUG_GET_ONCE_FLAGS_OPTION(ptx_debug, "PTX_DEBUG", ptx_debug_options, 0)

uint64_t
ptx_debug_flags(void)
{
   return debug_get_option_ptx_debug();
}

static const struct debug_control ptx_hw_feature_options[] = {
   {"dot4", PTX_HW_DOT4_8BIT},
   {"dot2", PTX_HW_DOT2_16BIT},
   {"fp16x2", PTX_HW_PACKED_FP16},
   {"fp8", PTX_HW_FP8},
   {"float_atomics", PTX_HW_FLOAT_ATOMICS},
   {"fp8_dot4", PTX_HW_FP8_DOT4},
   {"f16_dot2", PTX_HW_F16_DOT2},
   {"cmat_f16", PTX_HW_CMAT_F16},
   {"cmat_fp8", PTX_HW_CMAT_FP8},
   {NULL, 0},
};

uint32_t
ptx_hw_features_from_string(const char *str)
{
   if (!str)
      return 0;
   if (strcmp(str, "all") == 0)
      return ~0u;
   return parse_debug_string(str, ptx_hw_feature_options);
}

const char *
ptx_hw_feature_names(void)
{
   static char names[256];
   if (!names[0]) {
      size_t n = 0;
      for (unsigned i = 0; ptx_hw_feature_options[i].string; i++)
         n += snprintf(names + n, sizeof(names) - n, "%s,", ptx_hw_feature_options[i].string);
      snprintf(names + n, sizeof(names) - n, "all");
   }
   return names;
}
