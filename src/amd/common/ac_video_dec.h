/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_VIDEO_DEC_H
#define AC_VIDEO_DEC_H

#include "ac_video.h"
#include "ac_gpu_info.h"
#include "util/format/u_format.h"
#include "mmlib_decode.h"

struct ac_mmlib;

#define AC_VIDEO_DEC_MAX_REFS 17

enum ac_video_dec_protected_content {
   AC_VIDEO_DEC_PROTECTED_CONTENT_NONE = 0,
   AC_VIDEO_DEC_PROTECTED_CONTENT_CENC,
   AC_VIDEO_DEC_PROTECTED_CONTENT_LEGACY,
};

#define ac_video_dec_avc  _mmlib_dec_h264
#define ac_video_dec_hevc _mmlib_dec_h265
#define ac_video_dec_vp9  _mmlib_dec_vp9
#define ac_video_dec_av1  _mmlib_dec_av1

struct ac_video_dec_mpeg2 {
   uint8_t load_intra_quantiser_matrix;
   uint8_t load_nonintra_quantiser_matrix;
   uint8_t intra_quantiser_matrix[64];
   uint8_t nonintra_quantiser_matrix[64];
   uint8_t picture_coding_type;
   uint8_t f_code[2][2];
   uint8_t intra_dc_precision;
   uint8_t pic_structure;
   uint8_t top_field_first;
   uint8_t frame_pred_frame_dct;
   uint8_t concealment_motion_vectors;
   uint8_t q_scale_type;
   uint8_t intra_vlc_format;
   uint8_t alternate_scan;
};

struct ac_video_dec_vc1 {
   uint32_t profile;
   uint32_t level;
   uint8_t postprocflag;
   uint8_t pulldown;
   uint8_t interlace;
   uint8_t tfcntrflag;
   uint8_t finterpflag;
   uint8_t psf;
   uint8_t range_mapy_flag;
   uint8_t range_mapy;
   uint8_t range_mapuv_flag;
   uint8_t range_mapuv;
   uint8_t multires;
   uint8_t maxbframes;
   uint8_t overlap;
   uint8_t quantizer;
   uint8_t panscan_flag;
   uint8_t refdist_flag;
   uint8_t vstransform;
   uint8_t syncmarker;
   uint8_t rangered;
   uint8_t loopfilter;
   uint8_t fastuvmc;
   uint8_t extended_mv;
   uint8_t extended_dmv;
   uint8_t dquant;
};

struct ac_video_dec_mjpeg {
   mmlib_dec_mjpeg b;

   uint16_t crop_x;
   uint16_t crop_y;
   uint16_t crop_width;
   uint16_t crop_height;
};

struct ac_video_dec_session_param {
   enum ac_video_codec codec;
   enum ac_video_subsample sub_sample;
   uint32_t max_width;
   uint32_t max_height;
   uint32_t max_bit_depth;
   uint32_t max_num_ref;
};

struct ac_video_dec_create_cmd {
   void *cmd_buffer;
   uint64_t session_va;
   uint64_t embedded_va;
   void *embedded_ptr;

   struct {
      uint32_t cmd_dw;
   } out;
};

struct ac_video_dec_destroy_cmd {
   void *cmd_buffer;
   uint64_t embedded_va;
   void *embedded_ptr;

   struct {
      uint32_t cmd_dw;
   } out;
};

struct ac_video_dec_decode_cmd {
   void *cmd_buffer;
   uint64_t session_va;
   uint64_t session_tmz_va;
   uint64_t embedded_va;
   void *embedded_ptr;
   uint64_t bitstream_va;
   uint32_t bitstream_size;

   uint8_t num_refs;
   uint8_t ref_id[AC_VIDEO_DEC_MAX_REFS];
   uint8_t cur_id;
   struct ac_video_surface ref_surfaces[AC_VIDEO_DEC_MAX_REFS];

   uint32_t width;
   uint32_t height;
   struct ac_video_surface decode_surface;

   enum ac_video_dec_tier tier;
   bool low_latency;
   bool dpb_resize;

   struct {
      enum ac_video_dec_protected_content mode;
      void *key;
      uint32_t key_size;
   } protected_content;

   union {
      struct ac_video_dec_avc avc;
      struct ac_video_dec_hevc hevc;
      struct ac_video_dec_vp9 vp9;
      struct ac_video_dec_av1 av1;
      struct ac_video_dec_mjpeg mjpeg;
      struct ac_video_dec_mpeg2 mpeg2;
      struct ac_video_dec_vc1 vc1;
   } codec_param;

   struct {
      uint32_t cmd_dw;
   } out;
};

struct ac_video_dec {
   enum amd_ip_type ip_type;
   struct ac_video_dec_session_param param;

   uint32_t max_create_cmd_dw;
   uint32_t max_destroy_cmd_dw;
   uint32_t max_decode_cmd_dw;
   uint32_t session_size;
   uint32_t session_tmz_size;
   uint32_t embedded_size;

   enum ac_video_dec_tier tiers;

   void (*destroy)(struct ac_video_dec *dec);
   int (*init_session_buf)(struct ac_video_dec *dec, void *ptr);
   int (*build_create_cmd)(struct ac_video_dec *dec, struct ac_video_dec_create_cmd *cmd);
   int (*build_destroy_cmd)(struct ac_video_dec *dec, struct ac_video_dec_destroy_cmd *cmd);
   int (*build_decode_cmd)(struct ac_video_dec *dec, struct ac_video_dec_decode_cmd *cmd);
};

uint32_t ac_video_dec_dpb_size(struct ac_mmlib *mmlib, const struct radeon_info *info,
                               struct ac_video_dec_session_param *param);
void ac_video_dec_dpb_extent(struct ac_mmlib *mmlib, const struct radeon_info *info,
                             struct ac_video_dec_session_param *param,
                             uint32_t *width, uint32_t *height);
struct ac_video_dec *ac_create_video_decoder(struct ac_mmlib *mmlib, const struct radeon_info *info,
                                             struct ac_video_dec_session_param *param);
#endif
