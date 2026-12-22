/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_MMLIB_DEC_H
#define AC_MMLIB_DEC_H

#include "ac_video_dec.h"

void ac_mmlib_dec_dpb_extent(struct ac_mmlib *mmlib, const struct radeon_info *info,
                             struct ac_video_dec_session_param *param,
                             uint32_t *width, uint32_t *height);
struct ac_video_dec *ac_mmlib_create_video_decoder(struct ac_mmlib *mmlib, const struct radeon_info *info,
                                                   struct ac_video_dec_session_param *param);

#endif
