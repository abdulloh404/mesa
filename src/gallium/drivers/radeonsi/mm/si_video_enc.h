/*
 * Copyright 2025 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef SI_VIDEO_ENC_H
#define SI_VIDEO_ENC_H

#include "pipe/p_video_codec.h"
#include "winsys/radeon_winsys.h"
#include "util/u_dynarray.h"
#include "ac_video_enc.h"

struct si_vid_enc_fb_buffer {
   struct si_resource *res;
   void *data;
   uint32_t buffer_size;
   bool submitted;
};

struct si_video_enc {
   struct pipe_video_codec base;

   struct pipe_screen *screen;
   struct radeon_winsys *ws;
   struct radeon_cmdbuf cs;
   struct pipe_context *ectx;

   bool error;
   struct ac_video_enc *enc;
   struct ac_video_enc_codec_caps *caps;
   struct si_resource *ctx_buffer;
   struct si_resource *session_buffer;
   struct si_resource *metadata_buffer;
   struct si_resource *cdf_buffer;
   struct si_vid_enc_fb_buffer *fb;
   struct si_resource *bs_buffer;
   struct si_resource *qp_map;
   struct si_resource *dpb[17];
   struct si_resource *pre_dpb[17];

   unsigned task_id;
   unsigned dpb_size;
   unsigned fcb_offset;

   struct pipe_video_buffer *efc_target;
   mmlib_enc_color_format_conversion_param efc_param;
   mmlib_enc_rate_quality_control_layer_param rc_layer_param[4];
   mmlib_enc_rate_quality_control_picture_param rc_picture_param[4];

   union {
      struct {
         struct pipe_h264_enc_picture_desc *desc;
         mmlib_enc_avc_sps_param sps_param;
         mmlib_enc_avc_pps_param pps_param;
         mmlib_enc_avc_reference_picture_info l0_refs[16];
         mmlib_enc_avc_reference_picture_info l1_refs[16];
      } avc;

      struct {
         struct pipe_h265_enc_picture_desc *desc;
         mmlib_enc_hevc_sps_param sps_param;
         mmlib_enc_hevc_pps_param pps_param;
         mmlib_enc_hevc_reference_picture_info l0_refs[16];
         mmlib_enc_hevc_reference_picture_info l1_refs[16];
      } hevc;

      struct {
         struct pipe_av1_enc_picture_desc *desc;
         mmlib_enc_av1_sequence_header_param seq_param;
         mmlib_enc_av1_reference_frame_info refs[7];
      } av1;
   };
};

struct pipe_video_codec *si_create_video_encoder(struct pipe_context *context, const struct pipe_video_codec *templ);

#endif
