/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_UVD_ENC_H
#define AC_UVD_ENC_H

#include "ac_video_enc.h"

uint32_t ac_uvd_enc_dpb_size(const struct radeon_info *info, struct ac_video_enc_session_param *param);
void ac_uvd_enc_read_feedback(const struct radeon_info *info, struct ac_video_enc_feedback *feedback);
struct ac_video_enc *ac_uvd_create_video_encoder(const struct radeon_info *info, struct ac_video_enc_session_param *param);

#endif
