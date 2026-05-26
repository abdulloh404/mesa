/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_video_enc.h"
#include "ac_vcn_enc.h"
#include "ac_vce_enc.h"
#include "ac_uvd_enc.h"
#include "ac_mmlib_enc.h"

uint32_t
ac_video_enc_dpb_size(struct ac_mmlib *mmlib, const struct radeon_info *info,
                      struct ac_video_enc_session_param *param)
{
   if (info->nve_ip_version >= NVE_0_5_0)
      return ac_mmlib_enc_dpb_size(mmlib, info, param);
   else if (info->vcn_ip_version >= VCN_1_0_0)
      return ac_vcn_enc_dpb_size(info, param);
   else if (param->codec == AC_VIDEO_CODEC_AVC && info->ip[AMD_IP_VCE].num_queues)
      return ac_vce_enc_dpb_size(info, param);
   else if (param->codec == AC_VIDEO_CODEC_HEVC && info->ip[AMD_IP_UVD_ENC].num_queues)
      return ac_uvd_enc_dpb_size(info, param);
   return 0;
}

void
ac_video_enc_read_feedback(struct ac_mmlib *mmlib, const struct radeon_info *info,
                           struct ac_video_enc_feedback *feedback)
{
   if (info->nve_ip_version >= NVE_0_5_0)
      ac_mmlib_enc_read_feedback(mmlib, info, feedback);
   else if (info->vcn_ip_version >= VCN_1_0_0)
      ac_vcn_enc_read_feedback(info, feedback);
   else if (feedback->codec == AC_VIDEO_CODEC_AVC && info->ip[AMD_IP_VCE].num_queues)
      ac_vce_enc_read_feedback(info, feedback);
   else if (feedback->codec == AC_VIDEO_CODEC_HEVC && info->ip[AMD_IP_UVD_ENC].num_queues)
      ac_uvd_enc_read_feedback(info, feedback);
}

void
ac_video_enc_read_statistics(struct ac_mmlib *mmlib, const struct radeon_info *info,
                             struct ac_video_enc_statistics *statistics)
{
   if (info->vcn_ip_version >= VCN_1_0_0)
      ac_vcn_enc_read_statistics(info, statistics);
}

struct ac_video_enc *
ac_create_video_encoder(struct ac_mmlib *mmlib, const struct radeon_info *info,
                        struct ac_video_enc_session_param *param)
{
   if (info->nve_ip_version >= NVE_0_5_0)
      return ac_mmlib_create_video_encoder(mmlib, info, param);
   else if (info->vcn_ip_version >= VCN_1_0_0)
      return ac_vcn_create_video_encoder(info, param);
   else if (param->codec == AC_VIDEO_CODEC_AVC && info->ip[AMD_IP_VCE].num_queues)
      return ac_vce_create_video_encoder(info, param);
   else if (param->codec == AC_VIDEO_CODEC_HEVC && info->ip[AMD_IP_UVD_ENC].num_queues)
      return ac_uvd_create_video_encoder(info, param);
   return NULL;
}
