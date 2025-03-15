/*
 * Copyright 2025 Valve Corporation
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "compiler/libcl/libcl_vk.h"

uint32_t nir_load_push_constant__u32(uint offset, uint base, uint bytes,
                                     uint align_mul, uint align_offset);

static inline void
load_push_constants(void* output, uint32_t bytes)
{
   assert(bytes % 4 == 0);
   const uint32_t count = bytes / 4;
   const uint32_t align_mul = 256;
   uint32_t *out = output;

   #pragma unroll
   for (uint32_t i = 0; i < count; i++) {
      uint32_t offset = i * 4;
      out[i] = nir_load_push_constant__u32(offset, 0, bytes,
                                           align_mul, offset % align_mul);
   }
}