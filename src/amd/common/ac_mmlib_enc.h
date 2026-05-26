/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_MMLIB_ENC_H
#define AC_MMLIB_ENC_H

#include "ac_video_enc.h"

uint32_t ac_mmlib_enc_dpb_size(struct ac_mmlib *mmlib, const struct radeon_info *info,
                               struct ac_video_enc_session_param *param);
void ac_mmlib_enc_read_feedback(struct ac_mmlib *mmlib, const struct radeon_info *info,
                                struct ac_video_enc_feedback *feedback);
struct ac_video_enc *ac_mmlib_create_video_encoder(struct ac_mmlib *mmlib, const struct radeon_info *info,
                                                   struct ac_video_enc_session_param *param);

#endif
