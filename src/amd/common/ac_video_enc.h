/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_VIDEO_ENC_H
#define AC_VIDEO_ENC_H

#include "ac_video.h"
#include "ac_gpu_info.h"
#include "mmlib_encode.h"

struct ac_mmlib;

#define ac_video_enc_avc  _mmlib_enc_avc_build_encode_command_input
#define ac_video_enc_hevc _mmlib_enc_hevc_build_encode_command_input
#define ac_video_enc_av1  _mmlib_enc_av1_build_encode_command_input

struct ac_video_enc_session_param {
   enum ac_video_codec codec;
   enum ac_video_subsample sub_sample;
   uint32_t max_width;
   uint32_t max_height;
   uint32_t max_bit_depth;
   uint32_t max_num_ref;
   uint32_t max_num_temporal_layers;
   bool preencode;
};

struct ac_video_enc_init_cmd {
   void *cmd_buffer;
   uint32_t ib_offset;
   uint64_t session_va;
   uint64_t metadata_va;

   bool initialize;
   uint32_t aligned_width;
   uint32_t aligned_height;
   mmlib_enc_speed_quality_preset quality_preset;
   mmlib_enc_rate_quality_control_config *config;

   /* AVC only */
   uint32_t gop_size;
   uint32_t profile;
   uint32_t level;

   struct {
      uint32_t cmd_dw;
   } out;
};

struct ac_video_enc_destroy_cmd {
   void *cmd_buffer;
   uint32_t ib_offset;
   uint64_t session_va;

   struct {
      uint32_t cmd_dw;
   } out;
};

struct ac_video_enc_encode_cmd {
   void *cmd_buffer;
   uint32_t ib_offset;
   uint64_t session_va;
   uint64_t context_va;
   uint64_t metadata_va;
   uint64_t feedback_va;
   uint64_t statistics_va;
   uint64_t av1_cdf_table_va;
   uint64_t bitstream_va;
   uint32_t bitstream_size;
   uint64_t scratch_va;

   uint32_t num_refs;
   uint64_t recon_va;
   uint64_t ref0_va[16];
   uint64_t ref1_va[16];
   struct {
      uint64_t recon_va;
      uint64_t ref0_va[16];
      uint64_t ref1_va[16];
   } preencode;

   uint32_t dpb_width;
   uint32_t dpb_height;
   uint32_t padding_width;
   uint32_t padding_height;
   struct ac_video_surface encode_surface;
   struct ac_video_surface qp_map_surface;

   mmlib_enc_rate_control_method rc_method;

   /* AVC only */
   uint32_t gop_size;
   uint32_t gop_i_remain;
   uint32_t gop_p_remain;

   union {
      struct ac_video_enc_avc avc;
      struct ac_video_enc_hevc hevc;
      struct ac_video_enc_av1 av1;
   } codec_param;

   struct {
      uint32_t cmd_dw;
   } out;
};

struct ac_video_enc_feedback {
   enum ac_video_codec codec;
   void *feedback_ptr;
   uint32_t feedback_index;

   struct {
      uint32_t task_id;
      mmlib_enc_feedback_status status;
      uint32_t bitstream_size;
      uint32_t bitstream_offset;
   } out;
};

struct ac_video_enc_statistics {
   enum ac_video_codec codec;
   void *statistics_ptr;

   struct {
      uint32_t min_qp;
      uint32_t max_qp;
      uint32_t average_qp;
      uint32_t intra_pixels;
      uint32_t inter_pixels;
      uint32_t skipped_pixels;
   } out;
};

struct ac_video_enc_av1_tile_config {
   uint32_t picture_width;
   uint32_t picture_height;
   uint32_t num_tile_cols;
   uint32_t num_tile_rows;

   struct {
      uint32_t min_tile_rows;
      uint32_t max_tile_rows;
      uint32_t min_tile_cols;
      uint32_t max_tile_cols;
      uint32_t min_tile_width;
      uint32_t max_tile_width;
      uint32_t min_tile_area;
      uint32_t max_tile_area;
      uint32_t tile_size_bytes_minus1;
   } out;
};

struct ac_video_enc_scratch {
   struct ac_video_enc_encode_cmd *cmd;

   struct {
      uint32_t scratch_size;
   } out;
};

struct ac_video_enc {
   enum amd_ip_type ip_type;
   struct ac_video_enc_session_param param;

   uint32_t max_cmd_dw;
   uint32_t max_create_cmd_dw;
   uint32_t max_destroy_cmd_dw;
   uint32_t max_encode_cmd_dw;
   uint32_t context_size;
   uint32_t metadata_size;
   uint32_t av1_cdf_table_size;

   void (*destroy)(struct ac_video_enc *dec);
   int (*init_av1_cdf_table_buf)(struct ac_video_enc *enc, void *ptr);
   int (*query_av1_tile_config)(struct ac_video_enc *enc, struct ac_video_enc_av1_tile_config *config);
   int (*build_init_cmd)(struct ac_video_enc *enc, struct ac_video_enc_init_cmd *cmd);
   int (*build_destroy_cmd)(struct ac_video_enc *enc, struct ac_video_enc_destroy_cmd *cmd);
   int (*build_encode_cmd)(struct ac_video_enc *enc, struct ac_video_enc_encode_cmd *cmd);
   int (*query_encode_cmd_scratch)(struct ac_video_enc *enc, struct ac_video_enc_scratch *scratch);
};

uint32_t ac_video_enc_dpb_size(struct ac_mmlib *mmlib, const struct radeon_info *info,
                               struct ac_video_enc_session_param *param);
void ac_video_enc_read_feedback(struct ac_mmlib *mmlib, const struct radeon_info *info,
                                struct ac_video_enc_feedback *feedback);
void ac_video_enc_read_statistics(struct ac_mmlib *mmlib, const struct radeon_info *info,
                                  struct ac_video_enc_statistics *statistics);
struct ac_video_enc *ac_create_video_encoder(struct ac_mmlib *mmlib, const struct radeon_info *info,
                                             struct ac_video_enc_session_param *param);

#endif
