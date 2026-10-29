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
   DEBUG_NAMED_VALUE_END,
};

DEBUG_GET_ONCE_FLAGS_OPTION(ptx_debug, "PTX_DEBUG", ptx_debug_options, 0)

uint64_t
ptx_debug_flags(void)
{
   return debug_get_option_ptx_debug();
}
