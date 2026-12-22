/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_video_enc.h"

uint32_t ac_vce_enc_dpb_size(const struct radeon_info *info, struct ac_video_enc_session_param *param);
void ac_vce_enc_read_feedback(const struct radeon_info *info, struct ac_video_enc_feedback *feedback);
struct ac_video_enc *ac_vce_create_video_encoder(const struct radeon_info *info, struct ac_video_enc_session_param *param);
