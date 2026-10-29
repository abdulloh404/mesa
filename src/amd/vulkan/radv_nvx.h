/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_NVX_H
#define RADV_NVX_H

#include <stdint.h>

/* One image view handle: a 32-bit handle is the slot index, a 64-bit handle its address. */
struct radv_nvx_slot {
   uint32_t image_desc[8];
   uint32_t sampler_desc[4];
   uint32_t log2_bpp;
   uint32_t pad0[3];
   uint32_t raw_desc[8];
   uint32_t pad1[8];
};

struct radv_nvx_push {
   uint64_t kernarg_va;
   uint64_t pool_va;
   uint64_t module_data_va;
};

#endif
