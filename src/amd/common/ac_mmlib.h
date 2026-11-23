/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_MMLIB_H
#define AC_MMLIB_H

#include "ac_gpu_info.h"
#include "mmlib_decode.h"
#include "mmlib_encode.h"

struct ac_mmlib_ctx {
   mmlib_handle handle;
   uint32 supported_queue;
   mmlib_dec_func_table dec;
   mmlib_enc_func_table enc;

   mmlib_status (*destroy_context)(mmlib_handle);
};

struct ac_mmlib {
   struct ac_mmlib_ctx nve_dec;
   struct ac_mmlib_ctx nve_jpeg;
   struct ac_mmlib_ctx nve_enc;
};

mmlib_pixel_format ac_mmlib_pixel_format_from_pipe(enum pipe_format format);
struct ac_mmlib *ac_mmlib_create(const struct radeon_info *info);
void ac_mmlib_destroy(struct ac_mmlib *mmlib);
mmlib_status ac_mmlib_init_ctx(const struct radeon_info *info, enum amd_ip_type ip_type, struct ac_mmlib_ctx *ctx);

#endif
