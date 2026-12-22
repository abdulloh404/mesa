/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef SI_VIDEO_BITSTREAM_H
#define SI_VIDEO_BITSTREAM_H

#include "ac_video_bitstream.h"
#include "pipe/p_video_state.h"

void si_video_bs_h264_sps(struct ac_video_bitstream *bs, uint8_t nal_byte, struct pipe_h264_enc_seq_param *sps);
void si_video_bs_h264_pps(struct ac_video_bitstream *bs, uint8_t nal_byte, struct pipe_h264_enc_pic_control *pps);
void si_video_bs_hevc_vps(struct ac_video_bitstream *bs, struct pipe_h265_enc_vid_param *vps);
void si_video_bs_hevc_sps(struct ac_video_bitstream *bs, struct pipe_h265_enc_seq_param *sps);
void si_video_bs_hevc_pps(struct ac_video_bitstream *bs, struct pipe_h265_enc_pic_param *pps);
void si_video_bs_av1_seq(struct ac_video_bitstream *bs, uint8_t *obu_bytes, struct pipe_av1_enc_seq_param *seq);

#endif
