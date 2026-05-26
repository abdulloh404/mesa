/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_video_enc.h"

uint32_t
ac_video_enc_dpb_size(struct ac_mmlib *mmlib, const struct radeon_info *info,
                      struct ac_video_enc_session_param *param)
{
   return 0;
}

void
ac_video_enc_read_feedback(struct ac_mmlib *mmlib, const struct radeon_info *info,
                           struct ac_video_enc_feedback *feedback)
{
}

void
ac_video_enc_read_statistics(struct ac_mmlib *mmlib, const struct radeon_info *info,
                             struct ac_video_enc_statistics *statistics)
{
}

struct ac_video_enc *
ac_create_video_encoder(struct ac_mmlib *mmlib, const struct radeon_info *info,
                        struct ac_video_enc_session_param *param)
{
   return NULL;
}
