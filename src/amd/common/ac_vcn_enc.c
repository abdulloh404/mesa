/**************************************************************************
 *
 * Copyright 2024 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 *
 **************************************************************************/

#include <stdbool.h>

#include "ac_vcn.h"
#include "ac_vcn_enc.h"
#include "ac_video_bitstream.h"
#include "ac_gpu_info.h"
#include "ac_vcn_enc_av1_default_cdf.h"
#include "ac_cmdbuf.h"
#include "util/u_math.h"
#include "util/u_memory.h"

#define RENCODE_IB_PARAM_SESSION_INFO                                               0x00000001
#define RENCODE_IB_PARAM_TASK_INFO                                                  0x00000002
#define RENCODE_IB_PARAM_SESSION_INIT                                               0x00000003
#define RENCODE_IB_PARAM_LAYER_CONTROL                                              0x00000004
#define RENCODE_IB_PARAM_LAYER_SELECT                                               0x00000005
#define RENCODE_IB_PARAM_RATE_CONTROL_SESSION_INIT                                  0x00000006
#define RENCODE_IB_PARAM_RATE_CONTROL_LAYER_INIT                                    0x00000007
#define RENCODE_IB_PARAM_RATE_CONTROL_PER_PICTURE                                   0x00000008
#define RENCODE_IB_PARAM_QUALITY_PARAMS                                             0x00000009
#define RENCODE_IB_PARAM_SLICE_HEADER                                               0x0000000a
#define RENCODE_IB_PARAM_ENCODE_PARAMS                                              0x0000000b
#define RENCODE_IB_PARAM_INTRA_REFRESH                                              0x0000000c
#define RENCODE_IB_PARAM_ENCODE_CONTEXT_BUFFER                                      0x0000000d
#define RENCODE_IB_PARAM_VIDEO_BITSTREAM_BUFFER                                     0x0000000e
#define RENCODE_IB_PARAM_FEEDBACK_BUFFER                                            0x00000010
#define RENCODE_IB_PARAM_RATE_CONTROL_PER_PICTURE_EX                                0x0000001d
#define RENCODE_IB_PARAM_DIRECT_OUTPUT_NALU                                         0x00000020
#define RENCODE_IB_PARAM_QP_MAP                                                     0x00000021
#define RENCODE_IB_PARAM_ENCODE_LATENCY                                             0x00000022
#define RENCODE_IB_PARAM_ENCODE_STATISTICS                                          0x00000024

#define RENCODE_HEVC_IB_PARAM_SLICE_CONTROL                                         0x00100001
#define RENCODE_HEVC_IB_PARAM_SPEC_MISC                                             0x00100002
#define RENCODE_HEVC_IB_PARAM_DEBLOCKING_FILTER                                     0x00100003
#define RENCODE_HEVC_IB_PARAM_SLICE_INFO_VAR                                        0x00100004

#define RENCODE_H264_IB_PARAM_SLICE_CONTROL                                         0x00200001
#define RENCODE_H264_IB_PARAM_SPEC_MISC                                             0x00200002
#define RENCODE_H264_IB_PARAM_ENCODE_PARAMS                                         0x00200003
#define RENCODE_H264_IB_PARAM_DEBLOCKING_FILTER                                     0x00200004
#define RENCODE_H264_IB_PARAM_SLICE_INFO_VAR                                        0x00200005

#define RENCODE_V2_IB_PARAM_DIRECT_OUTPUT_NALU                                      0x0000000a
#define RENCODE_V2_IB_PARAM_SLICE_HEADER                                            0x0000000b
#define RENCODE_V2_IB_PARAM_INPUT_FORMAT                                            0x0000000c
#define RENCODE_V2_IB_PARAM_OUTPUT_FORMAT                                           0x0000000d
#define RENCODE_V2_IB_PARAM_ENCODE_PARAMS                                           0x0000000f
#define RENCODE_V2_IB_PARAM_INTRA_REFRESH                                           0x00000010
#define RENCODE_V2_IB_PARAM_ENCODE_CONTEXT_BUFFER                                   0x00000011
#define RENCODE_V2_IB_PARAM_VIDEO_BITSTREAM_BUFFER                                  0x00000012
#define RENCODE_V2_IB_PARAM_QP_MAP                                                  0x00000014
#define RENCODE_V2_IB_PARAM_FEEDBACK_BUFFER                                         0x00000015
#define RENCODE_V2_IB_PARAM_ENCODE_LATENCY                                          0x00000018
#define RENCODE_V2_IB_PARAM_ENCODE_STATISTICS                                       0x00000019

#define RENCODE_V4_IB_PARAM_CDF_DEFAULT_TABLE_BUFFER                                0x00000019
#define RENCODE_V4_IB_PARAM_ENCODE_STATISTICS                                       0x0000001a
#define RENCODE_V4_AV1_IB_PARAM_SPEC_MISC                                           0x00300001
#define RENCODE_V4_AV1_IB_PARAM_BITSTREAM_INSTRUCTION                               0x00300002

#define RENCODE_V5_IB_PARAM_METADATA_BUFFER                                         0x0000001c
#define RENCODE_V5_IB_PARAM_ENCODE_CONTEXT_BUFFER_OVERRIDE                          0x0000001d
#define RENCODE_V5_HEVC_IB_PARAM_ENCODE_PARAMS                                      0x00100004
#define RENCODE_V5_HEVC_IB_PARAM_SLICE_INFO_VAR                                     0x00100005
#define RENCODE_V5_AV1_IB_PARAM_TILE_CONFIG                                         0x00300002
#define RENCODE_V5_AV1_IB_PARAM_BITSTREAM_INSTRUCTION                               0x00300003
#define RENCODE_V5_AV1_IB_PARAM_ENCODE_PARAMS                                       0x00300004

#define enc_cs(value) (cmd_buf->cs.buf[cmd_buf->cs.cdw++] = (value))

#define enc_begin(cmd) \
   { \
      uint32_t *begin = &cmd_buf->cs.buf[cmd_buf->cs.cdw++]; \
      enc_cs(cmd)

#define enc_end() \
   *begin = (&cmd_buf->cs.buf[cmd_buf->cs.cdw] - begin) * 4; \
   cmd_buf->total_task_size += *begin; \
   }

struct ac_vcn_encoder {
   struct ac_video_enc base;

   const struct radeon_info *info;
   enum vcn_version vcn_version;
   uint32_t iface_version;
   rvcn_enc_cmd_t cmd;
};

struct cmd_buffer {
   struct ac_vcn_encoder *enc;
   struct ac_cmdbuf cs;
   struct rvcn_sq_var sq;
   struct ac_video_bitstream bs;
   uint32_t aligned_width;
   uint32_t aligned_height;
   uint32_t padding_width;
   uint32_t padding_height;
   uint32_t *task_size;
   uint32_t total_task_size;
   uint32_t *copy_start;
   uint32_t tile_widths[RENCODE_AV1_TILE_CONFIG_MAX_NUM_COLS];
   uint32_t tile_heights[RENCODE_AV1_TILE_CONFIG_MAX_NUM_ROWS];
   uint8_t primary_ref_frame;
   bool uniform_tile_spacing;
   bool skip_mode_allowed;
   bool skip_mode_present;
};

struct vcn_enc_dpb_sizes {
   uint32_t luma;
   uint32_t chroma;
   uint32_t pitch;
   uint32_t pre_luma;
   uint32_t pre_chroma;
   uint32_t pre_input;
   uint32_t pre_pitch;
   uint32_t coloc_cdf_context;
   uint32_t cdef_context;
   uint32_t session_context;
   uint32_t search_center_map;
};

static uint32_t pic_type_avc(mmlib_enc_avc_picture_type type)
{
   switch (type) {
   case MMLIB_ENC_AVC_PICTURE_TYPE_IDR:
   case MMLIB_ENC_AVC_PICTURE_TYPE_I:
      return RENCODE_PICTURE_TYPE_I;
   case MMLIB_ENC_AVC_PICTURE_TYPE_P:
      return RENCODE_PICTURE_TYPE_P;
   case MMLIB_ENC_AVC_PICTURE_TYPE_PSKIP:
      return RENCODE_PICTURE_TYPE_P_SKIP;
   case MMLIB_ENC_AVC_PICTURE_TYPE_B:
      return RENCODE_PICTURE_TYPE_B;
   default:
      UNREACHABLE("invalid pic type");
   }
}

static uint32_t pic_type_hevc(mmlib_enc_hevc_picture_type type)
{
   switch (type) {
   case MMLIB_ENC_HEVC_PICTURE_TYPE_IDR:
   case MMLIB_ENC_HEVC_PICTURE_TYPE_I:
      return RENCODE_PICTURE_TYPE_I;
   case MMLIB_ENC_HEVC_PICTURE_TYPE_P:
      return RENCODE_PICTURE_TYPE_P;
   case MMLIB_ENC_HEVC_PICTURE_TYPE_PSKIP:
      return RENCODE_PICTURE_TYPE_P_SKIP;
   case MMLIB_ENC_HEVC_PICTURE_TYPE_B:
      return RENCODE_PICTURE_TYPE_B;
   default:
      UNREACHABLE("invalid pic type");
   }
}

static uint32_t pic_type_av1(mmlib_enc_av1_frame_type type)
{
   switch (type) {
   case MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME:
   case MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME:
      return RENCODE_PICTURE_TYPE_I;
   case MMLIB_ENC_AV1_FRAME_TYPE_INTER_FRAME:
   case MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME:
      return RENCODE_PICTURE_TYPE_P;
   default:
      UNREACHABLE("invalid frame type");
   }
}

static bool
vcn_enc_check_fw_version(const struct radeon_info *info, uint32_t dec, uint32_t enc, uint32_t rev)
{
   return info->vcn_dec_version > dec || info->vcn_enc_minor_version > enc ||
          (info->vcn_dec_version == dec && info->vcn_enc_minor_version == enc && info->vcn_fw_revision >= rev);
}

static bool
vcn_enc_has_cu_qp_delta(const struct radeon_info *info)
{
   if (info->vcn_ip_version >= VCN_5_0_0)
      return true;
   else if (info->vcn_ip_version >= VCN_4_0_0)
      return info->vcn_enc_minor_version >= 7;
   else if (info->vcn_ip_version >= VCN_3_0_0)
      return info->vcn_enc_minor_version >= 26;
   else if (info->vcn_ip_version >= VCN_2_0_0)
      return info->vcn_enc_minor_version >= 20;
   else
      return false;
}

static bool
vcn_enc_has_dependent_slice(const struct radeon_info *info)
{
   if (info->vcn_ip_version >= VCN_5_0_0)
      return info->vcn_enc_minor_version >= 8;
   else if (info->vcn_ip_version >= VCN_4_0_0)
      return info->vcn_enc_minor_version >= 23;
   else
      return false;
}

static bool
vcn_enc_has_per_slice_loop_filter(const struct radeon_info *info)
{
   if (info->vcn_ip_version >= VCN_5_0_0)
      return true;
   else if (info->vcn_ip_version >= VCN_4_0_0)
      return vcn_enc_check_fw_version(info, 6, 19, 5);
   else if (info->vcn_ip_version >= VCN_3_0_0)
      return vcn_enc_check_fw_version(info, 3, 30, 3);
   else if (info->vcn_ip_version >= VCN_2_0_0)
      return vcn_enc_check_fw_version(info, 7, 21, 1);
   else
      return false;
}

static void
vcn_enc_query_dpb_sizes(const struct radeon_info *info, struct ac_video_enc_session_param *param,
                        uint32_t width, uint32_t height, struct vcn_enc_dpb_sizes *sizes)
{
   uint32_t rec_alignment = param->codec == AC_VIDEO_CODEC_AVC ? 16 : 64;
   uint32_t aligned_width = align(width, rec_alignment);
   uint32_t aligned_height = align(height, rec_alignment);
   uint32_t aligned_dpb_height = MAX2(256, aligned_height);

   memset(sizes, 0, sizeof(*sizes));

   sizes->pitch = align(aligned_width, 256);
   sizes->luma = align(sizes->pitch * aligned_dpb_height, 256);
   sizes->chroma = align(sizes->luma / 2, 256);

   if (param->preencode) {
      uint32_t pre_aligned_height = MAX2(align(aligned_height / 4, 256), 256);
      uint32_t pre_size  = DIV_ROUND_UP((aligned_width >> 2), rec_alignment) *
         DIV_ROUND_UP((aligned_height >> 2), rec_alignment);
      uint32_t full_size = DIV_ROUND_UP(aligned_width, rec_alignment) *
         DIV_ROUND_UP(aligned_height, rec_alignment);

      sizes->pre_pitch = align(aligned_width / 4, 256);
      sizes->pre_luma = align(sizes->pre_pitch * pre_aligned_height, 256);
      sizes->pre_chroma = align(sizes->pre_luma / 2, 256);
      sizes->pre_input = align(sizes->pre_pitch * pre_aligned_height, 256);

      if (info->vcn_ip_version < VCN_5_0_0) {
         uint32_t size = param->codec == AC_VIDEO_CODEC_AVC ? 4 : 52;
         sizes->search_center_map = align((pre_size * size + full_size) * 4, 256);
      } else if (info->vcn_ip_version != VCN_5_0_0) {
         uint32_t size = param->codec == AC_VIDEO_CODEC_AVC ? 8 : 24;
         sizes->search_center_map = align(full_size * size, 256);
      }
   }

   if (param->max_bit_depth == 10) {
      sizes->luma *= 2;
      sizes->chroma *= 2;
      sizes->pre_luma *= 2;
      sizes->pre_chroma *= 2;
      sizes->pre_input *= 2;
   }

   if (param->codec == AC_VIDEO_CODEC_AVC && info->vcn_ip_version >= VCN_3_0_0) {
      uint32_t size = align((align((aligned_width / 16), 64) / 2) * (aligned_height / 16), 256);
      if (info->vcn_ip_version >= VCN_5_0_0)
         sizes->coloc_cdf_context = size;
      else
         sizes->session_context = size;
   }

   if (param->codec == AC_VIDEO_CODEC_AV1) {
      sizes->coloc_cdf_context = RENCODE_AV1_FRAME_CONTEXT_CDF_TABLE_SIZE;
      sizes->cdef_context = RENCODE_AV1_CDEF_ALGORITHM_FRAME_CONTEXT_SIZE;
      sizes->session_context = RENCODE_AV1_SDB_FRAME_CONTEXT_SIZE;
   }
}

void ac_vcn_enc_init_cmds(rvcn_enc_cmd_t *cmd, enum vcn_version version)
{
   cmd->session_info = RENCODE_IB_PARAM_SESSION_INFO;
   cmd->task_info = RENCODE_IB_PARAM_TASK_INFO;
   cmd->session_init = RENCODE_IB_PARAM_SESSION_INIT;
   cmd->layer_control = RENCODE_IB_PARAM_LAYER_CONTROL;
   cmd->layer_select = RENCODE_IB_PARAM_LAYER_SELECT;
   cmd->rc_session_init = RENCODE_IB_PARAM_RATE_CONTROL_SESSION_INIT;
   cmd->rc_layer_init = RENCODE_IB_PARAM_RATE_CONTROL_LAYER_INIT;
   cmd->rc_per_pic = RENCODE_IB_PARAM_RATE_CONTROL_PER_PICTURE;
   cmd->rc_per_pic_ex = RENCODE_IB_PARAM_RATE_CONTROL_PER_PICTURE_EX;
   cmd->quality_params = RENCODE_IB_PARAM_QUALITY_PARAMS;
   cmd->nalu = RENCODE_IB_PARAM_DIRECT_OUTPUT_NALU;
   cmd->slice_header = RENCODE_IB_PARAM_SLICE_HEADER;
   cmd->enc_params = RENCODE_IB_PARAM_ENCODE_PARAMS;
   cmd->intra_refresh = RENCODE_IB_PARAM_INTRA_REFRESH;
   cmd->ctx = RENCODE_IB_PARAM_ENCODE_CONTEXT_BUFFER;
   cmd->bitstream = RENCODE_IB_PARAM_VIDEO_BITSTREAM_BUFFER;
   cmd->feedback = RENCODE_IB_PARAM_FEEDBACK_BUFFER;
   cmd->slice_control_hevc = RENCODE_HEVC_IB_PARAM_SLICE_CONTROL;
   cmd->spec_misc_hevc = RENCODE_HEVC_IB_PARAM_SPEC_MISC;
   cmd->deblocking_filter_hevc = RENCODE_HEVC_IB_PARAM_DEBLOCKING_FILTER;
   cmd->slice_control_h264 = RENCODE_H264_IB_PARAM_SLICE_CONTROL;
   cmd->spec_misc_h264 = RENCODE_H264_IB_PARAM_SPEC_MISC;
   cmd->enc_params_h264 = RENCODE_H264_IB_PARAM_ENCODE_PARAMS;
   cmd->deblocking_filter_h264 = RENCODE_H264_IB_PARAM_DEBLOCKING_FILTER;
   cmd->enc_statistics = RENCODE_IB_PARAM_ENCODE_STATISTICS;
   cmd->enc_qp_map = RENCODE_IB_PARAM_QP_MAP;
   cmd->enc_latency = RENCODE_IB_PARAM_ENCODE_LATENCY;

   if (version >= VCN_2_0_0) {
      cmd->nalu = RENCODE_V2_IB_PARAM_DIRECT_OUTPUT_NALU;
      cmd->slice_header = RENCODE_V2_IB_PARAM_SLICE_HEADER;
      cmd->input_format = RENCODE_V2_IB_PARAM_INPUT_FORMAT;
      cmd->output_format = RENCODE_V2_IB_PARAM_OUTPUT_FORMAT;
      cmd->enc_params = RENCODE_V2_IB_PARAM_ENCODE_PARAMS;
      cmd->intra_refresh = RENCODE_V2_IB_PARAM_INTRA_REFRESH;
      cmd->ctx = RENCODE_V2_IB_PARAM_ENCODE_CONTEXT_BUFFER;
      cmd->bitstream = RENCODE_V2_IB_PARAM_VIDEO_BITSTREAM_BUFFER;
      cmd->feedback = RENCODE_V2_IB_PARAM_FEEDBACK_BUFFER;
      cmd->enc_statistics = RENCODE_V2_IB_PARAM_ENCODE_STATISTICS;
      cmd->enc_qp_map = RENCODE_V2_IB_PARAM_QP_MAP;
      cmd->enc_latency = RENCODE_V2_IB_PARAM_ENCODE_LATENCY;
   }

   if (version >= VCN_4_0_0) {
      cmd->cdf_default_table_av1 = RENCODE_V4_IB_PARAM_CDF_DEFAULT_TABLE_BUFFER;
      cmd->enc_statistics = RENCODE_V4_IB_PARAM_ENCODE_STATISTICS;
      cmd->spec_misc_av1 = RENCODE_V4_AV1_IB_PARAM_SPEC_MISC;
      cmd->bitstream_instruction_av1 = RENCODE_V4_AV1_IB_PARAM_BITSTREAM_INSTRUCTION;
      cmd->slice_info_h264 = RENCODE_H264_IB_PARAM_SLICE_INFO_VAR;
      cmd->slice_info_hevc = RENCODE_HEVC_IB_PARAM_SLICE_INFO_VAR;
   }

   if (version >= VCN_5_0_0) {
      cmd->metadata = RENCODE_V5_IB_PARAM_METADATA_BUFFER;
      cmd->ctx_override = RENCODE_V5_IB_PARAM_ENCODE_CONTEXT_BUFFER_OVERRIDE;
      cmd->enc_params_hevc = RENCODE_V5_HEVC_IB_PARAM_ENCODE_PARAMS;
      cmd->tile_config_av1 = RENCODE_V5_AV1_IB_PARAM_TILE_CONFIG;
      cmd->bitstream_instruction_av1 = RENCODE_V5_AV1_IB_PARAM_BITSTREAM_INSTRUCTION;
      cmd->enc_params_av1 = RENCODE_V5_AV1_IB_PARAM_ENCODE_PARAMS;
      cmd->slice_info_hevc = RENCODE_V5_HEVC_IB_PARAM_SLICE_INFO_VAR;
   }
}

bool
ac_vcn_enc_variable_slice_mode_supported(const struct radeon_info *info, bool preencode)
{
   if (info->vcn_ip_version >= VCN_5_0_0) {
      if (preencode)
         return info->vcn_enc_minor_version > 12 ||
                (info->vcn_enc_minor_version == 12 && info->vcn_fw_revision >= 0xA);
      else
         return info->vcn_enc_minor_version >= 11;
   } else if (info->vcn_ip_version >= VCN_4_0_0) {
      if (preencode)
         return false; /* Need new FW */
      else
         return info->vcn_enc_minor_version >= 24;
   } else
      return false;
}

static void
vcn_enc_destroy(struct ac_video_enc *encoder)
{
   FREE(encoder);
}

static int
vcn_enc_init_av1_cdf_table_buf(struct ac_video_enc *encoder, void *ptr)
{
   memcpy(ptr, rvcn_av1_cdf_default_table, VCN_ENC_AV1_DEFAULT_CDF_SIZE);
   return 0;
}

static int
vcn_enc_query_av1_tile_config(struct ac_video_enc *encoder, struct ac_video_enc_av1_tile_config *config)
{
   struct ac_vcn_encoder *enc = (struct ac_vcn_encoder *)encoder;
   uint32_t width_sb = DIV_ROUND_UP(config->picture_width, 64);
   uint32_t height_sb = DIV_ROUND_UP(config->picture_height, 64);
   uint32_t min_tile_cols = width_sb * 64 > 4096 ? 2 : 1;
   uint32_t min_tile_width = enc->vcn_version >= VCN_5_0_0 ? 256 : 128;
   uint32_t max_tile_width = ((width_sb * 64 + min_tile_cols - 1) / min_tile_cols);
   uint32_t max_tile_height = MIN2(4096, (4096 * 2304 + min_tile_width - 1) / min_tile_width);

   config->out.min_tile_cols = min_tile_cols;
   config->out.min_tile_rows = (height_sb * 64 + max_tile_height - 1) / max_tile_height;
   config->out.max_tile_cols = 2;
   config->out.max_tile_rows = MIN2(16, height_sb);
   config->out.min_tile_width = min_tile_width / 64;
   config->out.max_tile_width = max_tile_width / 64;
   config->out.min_tile_area = config->out.min_tile_width;
   config->out.max_tile_area = config->out.max_tile_width * max_tile_height / 64;
   config->out.tile_size_bytes_minus1 = 3;
   return 0;
}

static void
vcn_enc_session_info(struct cmd_buffer *cmd_buf, uint64_t session_va)
{
   enc_begin(cmd_buf->enc->cmd.session_info);
   enc_cs(cmd_buf->enc->iface_version);
   enc_cs(session_va >> 32);
   enc_cs(session_va);
   enc_cs(cmd_buf->enc->vcn_version < VCN_3_0_0 ? RENCODE_ENGINE_TYPE_ENCODE : 0);
   enc_end();
}

static void
vcn_enc_task_info(struct cmd_buffer *cmd_buf, uint32_t task_id, uint64_t feedback_va)
{
   cmd_buf->total_task_size = 0;

   enc_begin(cmd_buf->enc->cmd.task_info);
   cmd_buf->task_size = &cmd_buf->cs.buf[cmd_buf->cs.cdw++];
   enc_cs(task_id);
   enc_cs(feedback_va ? 1 : 0);
   enc_end();
}

static void
vcn_enc_session_init(struct cmd_buffer *cmd_buf)
{
   uint32_t enc_standard;
   uint32_t wa_flags = 0;

   if (cmd_buf->enc->vcn_version == VCN_4_0_2 || cmd_buf->enc->vcn_version == VCN_4_0_5 ||
       cmd_buf->enc->vcn_version == VCN_4_0_6)
      wa_flags = 1;

   switch (cmd_buf->enc->base.param.codec) {
   case AC_VIDEO_CODEC_AVC:
      enc_standard = RENCODE_ENCODE_STANDARD_H264;
      break;
   case AC_VIDEO_CODEC_HEVC:
      enc_standard = RENCODE_ENCODE_STANDARD_HEVC;
      break;
   case AC_VIDEO_CODEC_AV1:
      enc_standard = RENCODE_ENCODE_STANDARD_AV1;
      break;
   default:
      UNREACHABLE("invalid codec");
   }

   enc_begin(cmd_buf->enc->cmd.session_init);
   enc_cs(enc_standard);
   enc_cs(cmd_buf->aligned_width);
   enc_cs(cmd_buf->aligned_height);
   enc_cs(cmd_buf->padding_width);
   enc_cs(cmd_buf->padding_height);
   enc_cs(cmd_buf->enc->base.param.preencode ? RENCODE_PREENCODE_MODE_4X : RENCODE_PREENCODE_MODE_NONE);
   enc_cs(cmd_buf->enc->base.param.preencode ? 1 : 0);
   if (cmd_buf->enc->vcn_version >= VCN_3_0_0)
      enc_cs(0); /* slice_output_enabled */
   enc_cs(0); /* display_remote */
   if (cmd_buf->enc->vcn_version >= VCN_4_0_0 && cmd_buf->enc->vcn_version < VCN_5_0_0)
      enc_cs(wa_flags);
   if (cmd_buf->enc->vcn_version >= VCN_4_0_0)
      enc_cs(0); /* slice_info_enabled */
   enc_end();
}

static void
vcn_enc_latency(struct cmd_buffer *cmd_buf, uint32_t latency)
{
   enc_begin(cmd_buf->enc->cmd.enc_latency);
   enc_cs(latency);
   enc_end();
}

static void
vcn_enc_quality_params(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_session_param *param)
{
   bool search_center_map = cmd_buf->enc->base.param.preencode;

   if (cmd_buf->enc->vcn_version == VCN_5_0_0)
      search_center_map = false;

   if (cmd_buf->enc->vcn_version >= VCN_3_0_0 &&
       cmd_buf->enc->vcn_version < VCN_4_0_0 &&
       cmd_buf->enc->base.param.codec == AC_VIDEO_CODEC_AVC)
      search_center_map = false;

   enc_begin(cmd_buf->enc->cmd.quality_params);
   enc_cs(param->vbaq_mode != MMLIB_ENC_VBAQ_MODE_NONE ? RENCODE_VBAQ_AUTO : 0);
   enc_cs(0); /* scene_change_sensitivity */
   enc_cs(0); /* scene_change_min_idr_interval */
   enc_cs(search_center_map ? 1 : 0);
   if (cmd_buf->enc->vcn_version >= VCN_2_0_0)
      enc_cs(0); /* vbaq_strength */
   enc_end();
}

static void
vcn_enc_rc_session_init(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_session_param *param)
{
   uint32_t rc_method = 0;

   switch (param->rate_control_method) {
   case MMLIB_ENC_RATE_CONTROL_METHOD_NONE:
      rc_method = RENCODE_RATE_CONTROL_METHOD_NONE;
      break;
   case MMLIB_ENC_RATE_CONTROL_METHOD_LATENCY_CONSTRAINED_VBR:
      rc_method = RENCODE_RATE_CONTROL_METHOD_LATENCY_CONSTRAINED_VBR;
      break;
   case MMLIB_ENC_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR:
      rc_method = RENCODE_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR;
      break;
   case MMLIB_ENC_RATE_CONTROL_METHOD_CBR:
      rc_method = RENCODE_RATE_CONTROL_METHOD_CBR;
      break;
   case MMLIB_ENC_RATE_CONTROL_METHOD_QUALITY_VBR:
      rc_method = RENCODE_RATE_CONTROL_METHOD_QUALITY_VBR;
      break;
   }

   enc_begin(cmd_buf->enc->cmd.rc_session_init);
   enc_cs(rc_method);
   enc_cs(param->initial_buffer_fullness);
   enc_end();
}

static void
vcn_enc_layer_control(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_config *param)
{
   enc_begin(cmd_buf->enc->cmd.layer_control);
   enc_cs(cmd_buf->enc->base.param.max_num_temporal_layers);
   enc_cs(param->num_temporal_layers);
   enc_end();
}

static void
vcn_enc_layer_select(struct cmd_buffer *cmd_buf, uint32_t index)
{
   enc_begin(cmd_buf->enc->cmd.layer_select);
   enc_cs(index);
   enc_end();
}

static uint32_t
vcn_per_frame_integer(uint32_t bitrate, uint32_t den, uint32_t num)
{
   uint64_t rate_den = (uint64_t)bitrate * (uint64_t)den;
   return (uint32_t)(rate_den / num);
}

static uint32_t
vcn_per_frame_frac(uint32_t bitrate, uint32_t den, uint32_t num)
{
   uint64_t rate_den = (uint64_t)bitrate * (uint64_t)den;
   uint64_t remainder = rate_den % num;
   return (uint32_t)((remainder << 32) / num);
}

static void
vcn_enc_rc_layer_init(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_layer_param *param)
{
   uint32_t frame_rate_num = param->frame_rate_numerator;
   uint32_t frame_rate_den = param->frame_rate_denominator;

   enc_begin(cmd_buf->enc->cmd.rc_layer_init);
   enc_cs(param->target_bit_rate);
   enc_cs(param->peak_bit_rate);
   enc_cs(frame_rate_num);
   enc_cs(frame_rate_den);
   enc_cs(param->vbv_buffer_size);
   enc_cs(vcn_per_frame_integer(param->target_bit_rate, frame_rate_den, frame_rate_num));
   enc_cs(vcn_per_frame_integer(param->peak_bit_rate, frame_rate_den, frame_rate_num));
   enc_cs(vcn_per_frame_frac(param->peak_bit_rate, frame_rate_den, frame_rate_num));
   enc_end();
}

static void
vcn_enc_slice_control_avc(struct cmd_buffer *cmd_buf, mmlib_enc_avc_encode_param *param)
{
   uint32_t mode = param->slice_control_mode == MMLIB_ENC_AVC_SLICE_CONTROL_MODE_VARIABLE_MB ?
      RENCODE_H264_SLICE_CONTROL_MODE_VARIABLE_MBS : RENCODE_H264_SLICE_CONTROL_MODE_FIXED_MBS;

   enc_begin(cmd_buf->enc->cmd.slice_control_h264);
   enc_cs(mode);
   enc_cs(param->slice_size);
   enc_end();

   if (param->slice_control_mode == MMLIB_ENC_AVC_SLICE_CONTROL_MODE_VARIABLE_MB) {
      enc_begin(cmd_buf->enc->cmd.slice_info_h264);
      enc_cs(param->num_slices);
      for (uint32_t i = 0; i < RENCODE_MAX_NUM_SLICES; i++)
         enc_cs(param->slice_sizes_array[i]);
      enc_end();
   }
}

static void
vcn_enc_spec_misc_avc(struct cmd_buffer *cmd_buf, mmlib_enc_avc_build_encode_command_input *param)
{
   uint32_t profile_idc;

   switch (param->p_sps_param->profile) {
   case MMLIB_ENC_AVC_PROFILE_BASELINE:
      profile_idc = 66;
      break;
   case MMLIB_ENC_AVC_PROFILE_MAIN:
      profile_idc = 77;
      break;
   case MMLIB_ENC_AVC_PROFILE_HIGH:
      profile_idc = 100;
      break;
   default:
      UNREACHABLE("invalid profile");
   }

   enc_begin(cmd_buf->enc->cmd.spec_misc_h264);
   enc_cs(param->p_pps_param->constrained_intra_pred_flag);
   enc_cs(param->p_pps_param->cabac_enable);
   enc_cs(param->p_slice_header_param->cabac_init_idc);
   if (cmd_buf->enc->vcn_version >= VCN_5_0_0)
      enc_cs(param->p_pps_param->transform_8x8_mode_flag);
   enc_cs(1); /* half_pel_motion_estimation */
   enc_cs(1); /* quarter_pel_motion_estimation */
   enc_cs(profile_idc);
   enc_cs(param->p_sps_param->level);
   if (cmd_buf->enc->vcn_version >= VCN_3_0_0) {
      enc_cs(1); /* b_picture_enabled */
      enc_cs(param->p_pps_param->weighted_bi_pred_mode == MMLIB_ENC_AVC_WEIGHTED_BI_PRED_MODE_DEFAULT ? 0 : 2);
   }
   enc_end();
}

static void
vcn_enc_deblocking_filter_avc(struct cmd_buffer *cmd_buf, mmlib_enc_avc_build_encode_command_input *param)
{
   enc_begin(cmd_buf->enc->cmd.deblocking_filter_h264);
   enc_cs(param->p_slice_header_param->disable_deblocking_filter_idc ? 1 : 0);
   enc_cs(param->p_slice_header_param->slice_alpha_c0_offset_div2);
   enc_cs(param->p_slice_header_param->slice_beta_offset_div2);
   enc_cs(param->p_pps_param->chroma_qp_index_offset);
   enc_cs(param->p_pps_param->second_chroma_qp_index_offset);
   enc_end();
}

static bool
vcn_enc_slice_header_avc(struct cmd_buffer *cmd_buf, mmlib_enc_avc_build_encode_command_input *param)
{
   uint32_t inst_index = 0;
   uint32_t bits_copied = 0;
   uint32_t instruction[RENCODE_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS] = {0};
   uint32_t num_bits[RENCODE_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS] = {0};
   mmlib_enc_avc_sps_param *sps = param->p_sps_param;
   mmlib_enc_avc_pps_param *pps = param->p_pps_param;
   mmlib_enc_avc_slice_header_param *slice = param->p_slice_header_param;
   mmlib_enc_avc_encode_param *enc = param->p_encode_param;

   enc_begin(cmd_buf->enc->cmd.slice_header);
   ac_video_bs_reset(&cmd_buf->bs, NULL, &cmd_buf->cs);
   ac_video_bs_set_emulation_prevention(&cmd_buf->bs, false);

   uint32_t cdw_start = cmd_buf->cs.cdw;

   if (enc->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_IDR)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0x65, 8);
   else if (!slice->is_reference_flag)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0x01, 8);
   else
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0x41, 8);

   ac_video_bs_flush_headers(&cmd_buf->bs);
   instruction[inst_index] = RENCODE_HEADER_INSTRUCTION_COPY;
   num_bits[inst_index] = cmd_buf->bs.bits_output - bits_copied;
   bits_copied = cmd_buf->bs.bits_output;
   inst_index++;

   instruction[inst_index] = RENCODE_H264_HEADER_INSTRUCTION_FIRST_MB;
   inst_index++;

   switch (enc->picture_type) {
   case MMLIB_ENC_AVC_PICTURE_TYPE_IDR:
   case MMLIB_ENC_AVC_PICTURE_TYPE_I:
   default:
      ac_video_bs_code_ue(&cmd_buf->bs, 7);
      break;
   case MMLIB_ENC_AVC_PICTURE_TYPE_P:
   case MMLIB_ENC_AVC_PICTURE_TYPE_PSKIP:
      ac_video_bs_code_ue(&cmd_buf->bs, 5);
      break;
   case MMLIB_ENC_AVC_PICTURE_TYPE_B:
      ac_video_bs_code_ue(&cmd_buf->bs, 6);
      break;
   }
   ac_video_bs_code_ue(&cmd_buf->bs, slice->pic_parameter_set_id);

   ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->frame_num, sps->log2_max_frame_num_minus4 + 4);

   if (enc->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_IDR)
      ac_video_bs_code_ue(&cmd_buf->bs, slice->idr_pic_id);

   if (sps->pic_order_cnt_type == 0)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->picture_order_count, sps->log2_max_pic_order_cnt_lsb_minus4 + 4);

   if (sps->pic_order_cnt_type == 1 && !sps->delta_pic_order_always_zero_flag)
      ac_video_bs_code_se(&cmd_buf->bs, slice->delta_pic_order_cnt0);

   if (pps->redundant_pic_cnt_present_flag)
      ac_video_bs_code_ue(&cmd_buf->bs, slice->redundant_pic_cnt);

   if (enc->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 1, 1); /* direct_spatial_mv_pred */

   if (enc->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_P || enc->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B) {
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->num_ref_idx_active_override_flag, 1);
      if (slice->num_ref_idx_active_override_flag) {
         ac_video_bs_code_ue(&cmd_buf->bs, slice->num_ref_idx_l0_active_minus1);
         if (enc->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B)
            ac_video_bs_code_ue(&cmd_buf->bs, slice->num_ref_idx_l1_active_minus1);
      }
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->ref_list0_mod_operations[0].operation ? 1 : 0, 1);
      if (slice->ref_list0_mod_operations[0].operation) {
         for (uint32_t i = 0; i < ARRAY_SIZE(slice->ref_list0_mod_operations); i++) {
            mmlib_enc_avc_ref_pic_mod_operation *op = &slice->ref_list0_mod_operations[i];
            ac_video_bs_code_ue(&cmd_buf->bs, op->operation ? op->operation - 1 : 3);
            if (op->operation == MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_SHORT_TERM_SUBTRACT ||
                op->operation == MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_SHORT_TERM_ADD)
               ac_video_bs_code_ue(&cmd_buf->bs, op->abs_diff_pic_num_minus1);
            else if (op->operation == MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_LONG_TERM)
               ac_video_bs_code_ue(&cmd_buf->bs, op->long_term_pic_num);
            else if (op->operation == MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_END)
               break;
         }
      }
      if (enc->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B) {
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->ref_list1_mod_operations[0].operation ? 1 : 0, 1);
         if (slice->ref_list1_mod_operations[0].operation) {
            for (uint32_t i = 0; i < ARRAY_SIZE(slice->ref_list1_mod_operations); i++) {
               mmlib_enc_avc_ref_pic_mod_operation *op = &slice->ref_list1_mod_operations[i];
               ac_video_bs_code_ue(&cmd_buf->bs, op->operation ? op->operation - 1 : 3);
               if (op->operation == MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_SHORT_TERM_SUBTRACT ||
                   op->operation == MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_SHORT_TERM_ADD)
                  ac_video_bs_code_ue(&cmd_buf->bs, op->abs_diff_pic_num_minus1);
               else if (op->operation == MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_LONG_TERM)
                  ac_video_bs_code_ue(&cmd_buf->bs, op->long_term_pic_num);
               else if (op->operation == MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_END)
                  break;
            }
         }
      }
   }

   if (enc->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_IDR) {
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->no_output_of_prior_pics_flag, 1);
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->long_term_reference_flag, 1);
   } else if (slice->is_reference_flag) {
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->ref_pic_marking_operations[0].operation ? 1 : 0, 1);
      if (slice->ref_pic_marking_operations[0].operation) {
         for (uint32_t i = 0; i < ARRAY_SIZE(slice->ref_pic_marking_operations); i++) {
            mmlib_enc_avc_ref_pic_marking_operation *op = &slice->ref_pic_marking_operations[i];
            ac_video_bs_code_ue(&cmd_buf->bs, op->operation);
            if (op->operation == MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_SHORT_TERM ||
                op->operation == MMLIB_ENC_AVC_REF_PIC_MARKING_OP_MARK_LONG_TERM)
               ac_video_bs_code_ue(&cmd_buf->bs, op->difference_of_pic_nums_minus1);
            if (op->operation == MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_LONG_TERM)
               ac_video_bs_code_ue(&cmd_buf->bs, op->long_term_pic_num);
            if (op->operation == MMLIB_ENC_AVC_REF_PIC_MARKING_OP_MARK_LONG_TERM ||
                op->operation == MMLIB_ENC_AVC_REF_PIC_MARKING_OP_MARK_CURRENT_AS_LONG_TERM)
               ac_video_bs_code_ue(&cmd_buf->bs, op->long_term_frame_idx);
            if (op->operation == MMLIB_ENC_AVC_REF_PIC_MARKING_OP_SET_MAX_LONG_TERM_INDEX)
               ac_video_bs_code_ue(&cmd_buf->bs, op->max_long_term_frame_idx_plus1);
            if (op->operation == MMLIB_ENC_AVC_REF_PIC_MARKING_OP_END)
               break;
         }
      }
   }

   if (enc->picture_type != MMLIB_ENC_AVC_PICTURE_TYPE_IDR &&
       enc->picture_type != MMLIB_ENC_AVC_PICTURE_TYPE_I &&
       pps->cabac_enable)
      ac_video_bs_code_ue(&cmd_buf->bs, slice->cabac_init_idc);

   ac_video_bs_flush_headers(&cmd_buf->bs);
   instruction[inst_index] = RENCODE_HEADER_INSTRUCTION_COPY;
   num_bits[inst_index] = cmd_buf->bs.bits_output - bits_copied;
   bits_copied = cmd_buf->bs.bits_output;
   inst_index++;

   instruction[inst_index] = RENCODE_H264_HEADER_INSTRUCTION_SLICE_QP_DELTA;
   inst_index++;

   if (pps->deblocking_filter_control_present_flag) {
      ac_video_bs_code_ue(&cmd_buf->bs, slice->disable_deblocking_filter_idc);
      if (!slice->disable_deblocking_filter_idc) {
         ac_video_bs_code_se(&cmd_buf->bs, slice->slice_alpha_c0_offset_div2);
         ac_video_bs_code_se(&cmd_buf->bs, slice->slice_beta_offset_div2);
      }
   }

   ac_video_bs_flush_headers(&cmd_buf->bs);
   instruction[inst_index] = RENCODE_HEADER_INSTRUCTION_COPY;
   num_bits[inst_index] = cmd_buf->bs.bits_output - bits_copied;
   bits_copied = cmd_buf->bs.bits_output;
   inst_index++;

   instruction[inst_index] = RENCODE_HEADER_INSTRUCTION_END;

   uint32_t cdw_filled = cmd_buf->cs.cdw - cdw_start;
   if (cdw_filled > RENCODE_SLICE_HEADER_TEMPLATE_MAX_TEMPLATE_SIZE_IN_DWORDS)
      return false;
   for (uint32_t i = 0; i < RENCODE_SLICE_HEADER_TEMPLATE_MAX_TEMPLATE_SIZE_IN_DWORDS - cdw_filled; i++)
      enc_cs(0);
   for (uint32_t i = 0; i < RENCODE_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS; i++) {
      enc_cs(instruction[i]);
      enc_cs(num_bits[i]);
   }
   enc_end();
   return true;
}

static void
vcn_enc_params(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   uint32_t pic_type;
   uint32_t recon_idx;
   uint32_t ref0_idx = 0xffffffff;

   switch (cmd_buf->enc->base.param.codec) {
   case AC_VIDEO_CODEC_AVC:
      pic_type = pic_type_avc(cmd->codec_param.avc.p_encode_param->picture_type);
      recon_idx = cmd->codec_param.avc.p_encode_param->reconstructed_picture_index;
      if (cmd->codec_param.avc.p_encode_param->num_list0_reference_pictures > 0)
         ref0_idx = cmd->codec_param.avc.p_encode_param->pp_list0_reference_pictures[0]->reference_picture_index;
      break;
   case AC_VIDEO_CODEC_HEVC:
      pic_type = pic_type_hevc(cmd->codec_param.hevc.p_encode_param->picture_type);
      recon_idx = cmd->codec_param.hevc.p_encode_param->reconstructed_picture_index;
      if (cmd->codec_param.hevc.p_encode_param->num_list0_reference_pictures > 0)
         ref0_idx = cmd->codec_param.hevc.p_encode_param->pp_list0_reference_pictures[0]->reference_picture_index;
      break;
   case AC_VIDEO_CODEC_AV1:
      pic_type = pic_type_av1(cmd->codec_param.av1.p_uncompressed_header_param->frame_type);
      if (cmd->codec_param.av1.p_uncompressed_header_param->reference_select == MMLIB_ENC_AV1_REFERENCE_SELECT_COMPOUND)
         pic_type = RENCODE_PICTURE_TYPE_B;
      recon_idx = cmd->codec_param.av1.p_encode_param->reconstructed_picture_index;
      for (uint32_t i = 0; i < 7; i++) {
         if (cmd->codec_param.av1.p_encode_param->references[i]) {
            ref0_idx = cmd->codec_param.av1.p_encode_param->references[i]->reference_picture_index;
            break;
         }
      }
      break;
   default:
      UNREACHABLE("invalid codec");
   }

   enc_begin(cmd_buf->enc->cmd.enc_params);
   enc_cs(pic_type);
   enc_cs(cmd->bitstream_size);
   enc_cs(cmd->encode_surface.planes[0].va >> 32);
   enc_cs(cmd->encode_surface.planes[0].va);
   if (cmd->encode_surface.num_planes > 1) {
      enc_cs(cmd->encode_surface.planes[1].va >> 32);
      enc_cs(cmd->encode_surface.planes[1].va);
   } else {
      enc_cs(0);
      enc_cs(0);
   }
   enc_cs(cmd->encode_surface.planes[0].surf->u.gfx9.surf_pitch);
   if (cmd->encode_surface.num_planes > 1)
      enc_cs(cmd->encode_surface.planes[1].surf->u.gfx9.surf_pitch);
   else
      enc_cs(0);
   enc_cs(cmd->encode_surface.planes[0].surf->u.gfx9.swizzle_mode);
   if (cmd_buf->enc->vcn_version < VCN_5_0_0) {
      enc_cs(ref0_idx);
      enc_cs(recon_idx);
   } else {
      enc_cs(0); /* reconstructed_picture_index */
   }
   enc_end();
}

static void
vcn_enc_params_avc(struct cmd_buffer *cmd_buf, mmlib_enc_avc_build_encode_command_input *param)
{
   enc_begin(cmd_buf->enc->cmd.enc_params_h264);
   if (cmd_buf->enc->vcn_version < VCN_3_0_0) {
      enc_cs(RENCODE_H264_PICTURE_STRUCTURE_FRAME);
      enc_cs(RENCODE_H264_INTERLACING_MODE_PROGRESSIVE);
      enc_cs(RENCODE_H264_PICTURE_STRUCTURE_FRAME);
      enc_cs(0xffffffff); /* reference_picture1_index */
   } else if (cmd_buf->enc->vcn_version < VCN_5_0_0) {
      enc_cs(RENCODE_H264_PICTURE_STRUCTURE_FRAME);
      enc_cs(param->p_slice_header_param->picture_order_count);
      enc_cs(RENCODE_H264_INTERLACING_MODE_PROGRESSIVE);
      if (param->p_encode_param->num_list0_reference_pictures > 0) {
         enc_cs(pic_type_avc(param->p_encode_param->pp_list0_reference_pictures[0]->picture_type));
         enc_cs(param->p_encode_param->pp_list0_reference_pictures[0]->is_long_term);
         enc_cs(RENCODE_H264_PICTURE_STRUCTURE_FRAME);
         enc_cs(param->p_encode_param->pp_list0_reference_pictures[0]->picture_order_cnt);
      } else {
         enc_cs(0);
         enc_cs(0);
         enc_cs(0);
         enc_cs(0);
      }
      if (param->p_encode_param->num_list0_reference_pictures > 1) {
         enc_cs(param->p_encode_param->pp_list0_reference_pictures[1]->reference_picture_index);
         enc_cs(pic_type_avc(param->p_encode_param->pp_list0_reference_pictures[1]->picture_type));
         enc_cs(param->p_encode_param->pp_list0_reference_pictures[1]->is_long_term);
         enc_cs(RENCODE_H264_PICTURE_STRUCTURE_FRAME);
         enc_cs(param->p_encode_param->pp_list0_reference_pictures[1]->picture_order_cnt);
      } else {
         enc_cs(0xffffffff);
         enc_cs(0);
         enc_cs(0);
         enc_cs(0);
         enc_cs(0);
      }
      if (param->p_encode_param->num_list1_reference_pictures > 0) {
         enc_cs(param->p_encode_param->pp_list1_reference_pictures[0]->reference_picture_index);
         enc_cs(pic_type_avc(param->p_encode_param->pp_list1_reference_pictures[0]->picture_type));
         enc_cs(param->p_encode_param->pp_list1_reference_pictures[0]->is_long_term);
         enc_cs(RENCODE_H264_PICTURE_STRUCTURE_FRAME);
         enc_cs(param->p_encode_param->pp_list1_reference_pictures[0]->picture_order_cnt);
      } else {
         enc_cs(0xffffffff);
         enc_cs(0);
         enc_cs(0);
         enc_cs(0);
         enc_cs(0);
      }
      enc_cs(param->p_slice_header_param->is_reference_flag ? 1 : 0);
   } else {
      uint32_t ref_idx = 1;
      enc_cs(RENCODE_H264_PICTURE_STRUCTURE_FRAME);
      enc_cs(param->p_slice_header_param->picture_order_count);
      enc_cs(param->p_slice_header_param->is_reference_flag ? 1 : 0);
      enc_cs(param->p_slice_header_param->long_term_reference_flag ? 1 : 0);
      enc_cs(RENCODE_H264_INTERLACING_MODE_PROGRESSIVE);
      for (uint32_t i = 0; i < RENCODE_H264_MAX_REFERENCE_LIST_SIZE; i++) {
         if (param->p_encode_param->num_list0_reference_pictures > i)
            enc_cs(ref_idx++);
         else
            enc_cs(0xffffffff);
      }
      enc_cs(param->p_encode_param->num_list0_reference_pictures);
      for (uint32_t i = 0; i < RENCODE_H264_MAX_REFERENCE_LIST_SIZE; i++) {
         if (param->p_encode_param->num_list1_reference_pictures > i)
            enc_cs(ref_idx++);
         else
            enc_cs(0xffffffff);
      }
      enc_cs(param->p_encode_param->num_list1_reference_pictures);
      enc_cs(0);
      enc_cs(0);
      enc_cs(param->p_encode_param->num_list0_reference_pictures > 1 ? 0 : 1);
      enc_cs(param->p_encode_param->num_list0_reference_pictures > 1 ? 1 : 0);
   }
   enc_end();
}

static void
vcn_enc_slice_control_hevc(struct cmd_buffer *cmd_buf, mmlib_enc_hevc_encode_param *param)
{
   uint32_t mode = param->slice_control_mode == MMLIB_ENC_HEVC_SLICE_CONTROL_MODE_VARIABLE_CTB ?
      RENCODE_HEVC_SLICE_CONTROL_MODE_VARIABLE_CTBS : RENCODE_HEVC_SLICE_CONTROL_MODE_FIXED_CTBS;

   enc_begin(cmd_buf->enc->cmd.slice_control_hevc);
   enc_cs(mode);
   enc_cs(param->slice_size);
   enc_cs(param->slice_segment_size);
   enc_cs(0xffffffff);
   enc_cs(0xffffffff);
   enc_end();

   if (param->slice_control_mode == MMLIB_ENC_HEVC_SLICE_CONTROL_MODE_VARIABLE_CTB) {
      enc_begin(cmd_buf->enc->cmd.slice_info_hevc);
      enc_cs(param->num_slice_segments);
      for (uint32_t i = 0; i < RENCODE_MAX_NUM_SLICES; i++) {
         enc_cs(param->slice_segment_info[i].num_ctbs_per_segment);
         enc_cs(param->slice_segment_info[i].is_independent);
      }
      enc_end();
   }
}

static void
vcn_enc_spec_misc_hevc(struct cmd_buffer *cmd_buf, mmlib_enc_hevc_build_encode_command_input *param)
{
   enc_begin(cmd_buf->enc->cmd.spec_misc_hevc);
   enc_cs(param->p_sps_param->log2_min_luma_coding_block_size_minus3);
   enc_cs(param->p_sps_param->amp_enabled_flag ? 0 : 1);
   enc_cs(param->p_sps_param->strong_intra_smoothing_enabled_flag ? 1 : 0);
   enc_cs(param->p_pps_param->constrained_intra_pred_flag ? 1 : 0);
   enc_cs(param->p_slice_header_param->cabac_init_flag ? 1 : 0);
   enc_cs(1); /* half_pel_motion_estimation */
   enc_cs(1); /* quarter_pel_motion_estimation */
   if (cmd_buf->enc->vcn_version >= VCN_3_0_0) {
      enc_cs(param->p_pps_param->transform_skip_enabled_flag ? 0 : 1);
      if (cmd_buf->enc->vcn_version >= VCN_5_0_0)
         enc_cs(0); /* transquant_bypass_enabled */
   }
   if (cmd_buf->enc->vcn_version >= VCN_2_0_0)
      enc_cs(param->p_pps_param->cu_qp_delta_enabled_flag ? 1 : 0);
   enc_end();
}

static void
vcn_enc_deblocking_filter_hevc(struct cmd_buffer *cmd_buf, mmlib_enc_hevc_build_encode_command_input *param)
{
   bool loop_filter_across_slices_enabled = param->p_slice_header_param->loop_filter_across_slices_enabled;

   if (!vcn_enc_has_per_slice_loop_filter(cmd_buf->enc->info))
      loop_filter_across_slices_enabled = param->p_pps_param->pps_loop_filter_across_slices_enabled_flag;

   enc_begin(cmd_buf->enc->cmd.deblocking_filter_hevc);
   enc_cs(loop_filter_across_slices_enabled ? 1 : 0);
   enc_cs(param->p_slice_header_param->deblocking_filter_disabled ? 1 : 0);
   enc_cs(param->p_slice_header_param->beta_offset_div2);
   enc_cs(param->p_slice_header_param->tc_offset_div2);
   enc_cs(param->p_pps_param->pps_cb_qp_offset);
   enc_cs(param->p_pps_param->pps_cr_qp_offset);
   if (cmd_buf->enc->vcn_version >= VCN_2_0_0)
      enc_cs(param->p_slice_header_param->sao_disabled ? 1 : 0);
   enc_end();
}

static void
vcn_enc_header_copy(struct cmd_buffer *cmd_buf, uint32_t *instruction, uint32_t *num_bits,
                    uint32_t *inst_index, uint32_t *bits_copied)
{
   ac_video_bs_flush_headers(&cmd_buf->bs);

   if (cmd_buf->bs.bits_output == *bits_copied)
      return;

   instruction[*inst_index] = RENCODE_HEADER_INSTRUCTION_COPY;
   num_bits[*inst_index] = cmd_buf->bs.bits_output - *bits_copied;
   *bits_copied = cmd_buf->bs.bits_output;
   (*inst_index)++;
}

static bool
vcn_enc_slice_header_hevc(struct cmd_buffer *cmd_buf, mmlib_enc_hevc_build_encode_command_input *param)
{
   uint32_t inst_index = 0;
   uint32_t bits_copied = 0;
   uint32_t num_pic_total_curr = 0;
   uint32_t instruction[RENCODE_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS] = {0};
   uint32_t num_bits[RENCODE_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS] = {0};
   mmlib_enc_hevc_sps_param *sps = param->p_sps_param;
   mmlib_enc_hevc_pps_param *pps = param->p_pps_param;
   mmlib_enc_hevc_slice_header_param *slice = param->p_slice_header_param;
   mmlib_enc_hevc_encode_param *enc = param->p_encode_param;

   enc_begin(cmd_buf->enc->cmd.slice_header);
   ac_video_bs_reset(&cmd_buf->bs, NULL, &cmd_buf->cs);
   ac_video_bs_set_emulation_prevention(&cmd_buf->bs, false);

   uint32_t cdw_start = cmd_buf->cs.cdw;

   ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0x0, 1);
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->nal_type, 6);
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0x0, 6);
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->temporal_id + 1, 3);

   vcn_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);
   instruction[inst_index++] = RENCODE_HEVC_HEADER_INSTRUCTION_FIRST_SLICE;

   if (slice->nal_type >= 16 && slice->nal_type <= 23)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->no_output_of_prior_pics_flag, 1);

   ac_video_bs_code_ue(&cmd_buf->bs, slice->slice_pic_parameter_set_id);

   vcn_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);

   if (vcn_enc_has_dependent_slice(cmd_buf->enc->info)) {
      if (pps->dependent_slice_segments_enabled_flag)
         instruction[inst_index++] = RENCODE_HEVC_HEADER_INSTRUCTION_DEPENDENT_SLICE_SEGMENT_FLAG;
      instruction[inst_index++] = RENCODE_HEVC_HEADER_INSTRUCTION_SLICE_SEGMENT_ADDRESS;
   } else {
      instruction[inst_index++] = RENCODE_HEVC_HEADER_INSTRUCTION_SLICE_SEGMENT;
   }

   instruction[inst_index] = RENCODE_HEVC_HEADER_INSTRUCTION_DEPENDENT_SLICE_END;
   inst_index++;

   switch (enc->picture_type) {
   case MMLIB_ENC_HEVC_PICTURE_TYPE_IDR:
   case MMLIB_ENC_HEVC_PICTURE_TYPE_I:
      ac_video_bs_code_ue(&cmd_buf->bs, 2);
      break;
   case MMLIB_ENC_HEVC_PICTURE_TYPE_P:
   case MMLIB_ENC_HEVC_PICTURE_TYPE_PSKIP:
      ac_video_bs_code_ue(&cmd_buf->bs, 1);
      break;
   case MMLIB_ENC_HEVC_PICTURE_TYPE_B:
   case MMLIB_ENC_HEVC_PICTURE_TYPE_BSKIP:
      ac_video_bs_code_ue(&cmd_buf->bs, 0);
      break;
   }

   if (pps->output_flag_present_flag)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->pic_output_flag, 1);

   if (slice->nal_type != 19 && slice->nal_type != 20) {
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->pic_order_cnt_val, sps->log2_max_pic_order_cnt_lsb_minus4 + 4);
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->short_term_ref_pic_set_sps_flag, 1);
      if (!slice->short_term_ref_pic_set_sps_flag) {
         mmlib_enc_hevc_short_term_ref_pic_set *rps = slice->p_short_term_ref_pic_set;
         if (sps->num_short_term_ref_pic_sets > 0)
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, rps->inter_ref_pic_set_prediction_flag, 1);
         if (rps->inter_ref_pic_set_prediction_flag) {
            ac_video_bs_code_ue(&cmd_buf->bs, rps->delta_idx_minus1);
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, rps->delta_rps_sign, 1);
            ac_video_bs_code_ue(&cmd_buf->bs, rps->abs_delta_rps_minus1);

            uint32_t ref_rps_idx = sps->num_short_term_ref_pic_sets - (rps->delta_idx_minus1 + 1);
            mmlib_enc_hevc_short_term_ref_pic_set *ref_rps = &sps->short_term_ref_pic_set[ref_rps_idx];
            for (uint32_t i = 0; i <= (ref_rps->num_negative_pics + ref_rps->num_positive_pics); i++) {
               ac_video_bs_code_fixed_bits(&cmd_buf->bs, rps->used_by_curr_pic_flag[i], 1);
               if (!rps->used_by_curr_pic_flag[i])
                  ac_video_bs_code_fixed_bits(&cmd_buf->bs, rps->use_delta_flag[i], 1);
               else
                  num_pic_total_curr++;
            }
         } else {
            ac_video_bs_code_ue(&cmd_buf->bs, rps->num_negative_pics);
            ac_video_bs_code_ue(&cmd_buf->bs, rps->num_positive_pics);
            for (uint32_t i = 0; i < rps->num_negative_pics; i++) {
               ac_video_bs_code_ue(&cmd_buf->bs, rps->delta_poc_s0_minus1[i]);
               ac_video_bs_code_fixed_bits(&cmd_buf->bs, rps->used_by_curr_pic_s0_flag[i], 1);
               if (rps->used_by_curr_pic_s0_flag[i])
                  num_pic_total_curr++;
            }
            for (uint32_t i = 0; i < rps->num_positive_pics; i++) {
               ac_video_bs_code_ue(&cmd_buf->bs, rps->delta_poc_s1_minus1[i]);
               ac_video_bs_code_fixed_bits(&cmd_buf->bs, rps->used_by_curr_pic_s1_flag[i], 1);
               if (rps->used_by_curr_pic_s1_flag[i])
                  num_pic_total_curr++;
            }
         }
      } else {
         if (sps->num_short_term_ref_pic_sets > 1) {
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->short_term_ref_pic_set_idx,
                  util_logbase2_ceil(sps->num_short_term_ref_pic_sets));
         }

         mmlib_enc_hevc_short_term_ref_pic_set *rps = &sps->short_term_ref_pic_set[slice->short_term_ref_pic_set_idx];
         for (uint32_t i = 0; i < rps->num_negative_pics; i++) {
            if (rps->used_by_curr_pic_s0_flag[i])
               num_pic_total_curr++;
         }
         for (uint32_t i = 0; i < rps->num_positive_pics; i++) {
            if (rps->used_by_curr_pic_s1_flag[i])
               num_pic_total_curr++;
         }
      }

      if (sps->long_term_ref_pics_present_flag) {
         if (sps->num_long_term_ref_pics_sps > 0)
            ac_video_bs_code_ue(&cmd_buf->bs, slice->num_long_term_sps);
         ac_video_bs_code_ue(&cmd_buf->bs, slice->num_long_term_pics);
         for (uint32_t i = 0; i < slice->num_long_term_sps + slice->num_long_term_pics; i++) {
            if (i < slice->num_long_term_sps) {
               if (sps->num_long_term_ref_pics_sps > 1)
                  ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->lt_idx_sps[i], util_logbase2_ceil(sps->num_long_term_ref_pics_sps));
            } else {
               ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->poc_lsb_lt[i], sps->log2_max_pic_order_cnt_lsb_minus4 + 4);
               ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->used_by_curr_pic_lt_flag[i], 1);
               if (slice->used_by_curr_pic_lt_flag[i])
                  num_pic_total_curr++;
            }
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->delta_poc_msb_present_flag[i], 1);
            if (slice->delta_poc_msb_present_flag[i])
               ac_video_bs_code_ue(&cmd_buf->bs, slice->delta_poc_msb_cycle_lt[i]);
         }
      }

      if (sps->sps_temporal_mvp_enabled_flag)
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->slice_temporal_mvp_enabled_flag, 1);
   }

   if (sps->sample_adaptive_offset_enabled_flag) {
      if (slice->sao_disabled) {
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1);
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1);
      } else {
         vcn_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);
         instruction[inst_index++] = RENCODE_HEVC_HEADER_INSTRUCTION_SAO_ENABLE;
      }
   }

   if (enc->picture_type == MMLIB_ENC_HEVC_PICTURE_TYPE_P) {
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* num_ref_idx_active_override_flag */
      if (pps->lists_modification_present_flag && num_pic_total_curr > 1) {
         uint32_t num_pic_bits = util_logbase2_ceil(num_pic_total_curr);
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->ref_pic_list_modification_flag_l0, 1);
         if (slice->ref_pic_list_modification_flag_l0)
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->reference_list0_modifications[0], num_pic_bits);
      }
      if (pps->cabac_init_present_flag)
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->cabac_init_flag, 1);
      ac_video_bs_code_ue(&cmd_buf->bs, 0); /* five_minus_max_num_merge_cand */
   }

   vcn_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);
   instruction[inst_index++] = RENCODE_HEVC_HEADER_INSTRUCTION_SLICE_QP_DELTA;

   if (pps->pps_slice_chroma_qp_offsets_present_flag) {
      /* The offsets must always be 0, FW can only use the PPS values. */
      ac_video_bs_code_se(&cmd_buf->bs, 0);
      ac_video_bs_code_se(&cmd_buf->bs, 0);
   }

   if (pps->deblocking_filter_override_enabled_flag) {
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->deblocking_filter_override_flag, 1);
      if (slice->deblocking_filter_override_flag) {
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->deblocking_filter_disabled, 1);
         if (!slice->deblocking_filter_disabled) {
            ac_video_bs_code_se(&cmd_buf->bs, slice->beta_offset_div2);
            ac_video_bs_code_se(&cmd_buf->bs, slice->tc_offset_div2);
         }
      }
   }

   if (pps->pps_loop_filter_across_slices_enabled_flag && (!slice->deblocking_filter_disabled || !slice->sao_disabled)) {
      if (!slice->sao_disabled) {
         vcn_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);
         instruction[inst_index++] = RENCODE_HEVC_HEADER_INSTRUCTION_LOOP_FILTER_ACROSS_SLICES_ENABLE;
      } else {
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->loop_filter_across_slices_enabled, 1);
      }
   }

   vcn_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);
   instruction[inst_index] = RENCODE_HEADER_INSTRUCTION_END;

   uint32_t cdw_filled = cmd_buf->cs.cdw - cdw_start;
   if (cdw_filled > RENCODE_SLICE_HEADER_TEMPLATE_MAX_TEMPLATE_SIZE_IN_DWORDS)
      return false;
   for (uint32_t i = 0; i < RENCODE_SLICE_HEADER_TEMPLATE_MAX_TEMPLATE_SIZE_IN_DWORDS - cdw_filled; i++)
      enc_cs(0);
   for (uint32_t i = 0; i < RENCODE_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS; i++) {
      enc_cs(instruction[i]);
      enc_cs(num_bits[i]);
   }
   enc_end();
   return true;
}

static void
vcn_enc_params_hevc(struct cmd_buffer *cmd_buf, mmlib_enc_hevc_build_encode_command_input *param)
{
   if (cmd_buf->enc->vcn_version < VCN_5_0_0)
      return;

   enc_begin(cmd_buf->enc->cmd.enc_params_hevc);
   for (uint32_t i = 0; i < RENCODE_HEVC_MAX_REFERENCE_LIST_SIZE; i++) {
      if (param->p_encode_param->num_list0_reference_pictures > i)
         enc_cs(i + 1);
      else
         enc_cs(0xffffffff);
   }
   enc_cs(param->p_encode_param->num_list0_reference_pictures);
   enc_cs(0); /* reference_picture_list_index */
   enc_end();
}

static void
vcn_enc_tile_config_av1(struct cmd_buffer *cmd_buf, mmlib_enc_av1_encode_param *param)
{
   uint32_t sb_w = DIV_ROUND_UP(cmd_buf->aligned_width, 64);
   uint32_t sb_h = DIV_ROUND_UP(cmd_buf->aligned_height, 64);

   /* MMLIB: No api to use tile widths/heights from app */

   cmd_buf->uniform_tile_spacing = util_is_power_of_two_or_zero(param->num_tile_rows);

   uint32_t tile_w = DIV_ROUND_UP(sb_w, param->num_tile_cols);
   if (tile_w * (param->num_tile_cols - 1) >= sb_w) {
      tile_w = sb_w / param->num_tile_cols;
      cmd_buf->uniform_tile_spacing = false;
   }
   for (uint32_t i = 0; i < param->num_tile_cols; i++) {
      if (i == param->num_tile_cols - 1)
         tile_w = sb_w - (i * tile_w);
      cmd_buf->tile_widths[i] = tile_w;
   }

   uint32_t tile_h = DIV_ROUND_UP(sb_h, param->num_tile_rows);
   if (tile_h * (param->num_tile_rows - 1) >= sb_h) {
      tile_h = sb_h / param->num_tile_rows;
      cmd_buf->uniform_tile_spacing = false;
   }
   for (uint32_t i = 0; i < param->num_tile_rows; i++) {
      if (i == param->num_tile_rows - 1)
         tile_h = sb_h - (i * tile_h);
      cmd_buf->tile_heights[i] = tile_h;
   }

   if (cmd_buf->enc->vcn_version >= VCN_5_0_0) {
      enc_begin(cmd_buf->enc->cmd.tile_config_av1);
      enc_cs(param->num_tile_cols);
      enc_cs(param->num_tile_rows);
      for (uint32_t i = 0; i < RENCODE_AV1_TILE_CONFIG_MAX_NUM_COLS; i++)
         enc_cs(cmd_buf->tile_widths[i]);
      for (uint32_t i = 0; i < RENCODE_AV1_TILE_CONFIG_MAX_NUM_ROWS; i++)
         enc_cs(cmd_buf->tile_heights[i]);
      enc_cs(1); /* num_tile_groups */
      enc_cs(0); /* tile_groups[0].start */
      enc_cs(param->num_tile_cols * param->num_tile_rows - 1); /* tile_groups[0].end */
      for (uint32_t i = 1; i < RENCODE_AV1_TILE_CONFIG_MAX_NUM_COLS * RENCODE_AV1_TILE_CONFIG_MAX_NUM_ROWS; i++) {
         enc_cs(0);
         enc_cs(0);
      }
      enc_cs(param->context_update_tile_id ? RENCODE_AV1_CONTEXT_UPDATE_TILE_ID_MODE_CUSTOMIZED : RENCODE_AV1_CONTEXT_UPDATE_TILE_ID_MODE_DEFAULT);
      enc_cs(param->context_update_tile_id);
      enc_cs(3); /* tile_size_bytes_minus_1 */
      enc_end();
   }
}

static int32_t
vcn_enc_relative_dist(mmlib_enc_av1_build_encode_command_input *param, uint32_t a, uint32_t b)
{
   uint32_t diff = a - b;
   uint32_t m = 1 << param->p_sequence_header_param->order_hint_bits_minus1;
   diff = (diff & (m - 1)) - (diff & m);
   return diff;
}

static bool
vcn_enc_skip_mode_allowed(mmlib_enc_av1_build_encode_command_input *param, uint32_t frames[2])
{
   if (param->p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME ||
       param->p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME ||
       param->p_uncompressed_header_param->reference_select != MMLIB_ENC_AV1_REFERENCE_SELECT_COMPOUND ||
       !param->p_sequence_header_param->enable_order_hint)
      return false;

   int32_t forward_idx = -1, backward_idx = -1;
   uint32_t forward_hint = 0, backward_hint = 0;

   for (uint32_t i = 0; i < RENCODE_AV1_REFS_PER_FRAME; i++) {
      uint32_t slot = param->p_uncompressed_header_param->ref_frame_idx[i];
      uint32_t ref_hint = param->p_uncompressed_header_param->ref_order_hint[slot];
      int32_t dist = vcn_enc_relative_dist(param, ref_hint, param->p_uncompressed_header_param->order_hint);
      if (dist < 0) {
         if (forward_idx < 0 || vcn_enc_relative_dist(param, ref_hint, forward_hint) > 0) {
            forward_idx = i;
            forward_hint = ref_hint;
         }
      } else if (dist > 0) {
         if (backward_idx < 0 || vcn_enc_relative_dist(param, ref_hint, backward_hint) < 0) {
            backward_idx = i;
            backward_hint = ref_hint;
         }
      }
   }

   if (forward_idx < 0)
      return false;

   if (backward_idx >= 0) {
      frames[0] = MIN2(forward_idx, backward_idx);
      frames[1] = MAX2(forward_idx, backward_idx);
      return true;
   }

   int32_t second_forward_idx = -1;
   uint32_t second_forward_hint;

   for (uint32_t i = 0; i < RENCODE_AV1_REFS_PER_FRAME; i++) {
      uint32_t slot = param->p_uncompressed_header_param->ref_frame_idx[i];
      uint32_t ref_hint = param->p_uncompressed_header_param->ref_order_hint[slot];
      if (vcn_enc_relative_dist(param, ref_hint, forward_hint) < 0) {
         if (second_forward_idx < 0 || vcn_enc_relative_dist(param, ref_hint, second_forward_hint) > 0) {
            second_forward_idx = i;
            second_forward_hint = ref_hint;
         }
      }
   }

   if (second_forward_idx < 0)
      return false;

   frames[0] = MIN2(forward_idx, second_forward_idx);
   frames[1] = MAX2(forward_idx, second_forward_idx);
   return true;
}

static void
vcn_enc_spec_misc_av1(struct cmd_buffer *cmd_buf, mmlib_enc_av1_build_encode_command_input *param)
{
   uint32_t skip_frames[2];
   uint32_t precision = RENCODE_AV1_MV_PRECISION_DISALLOW_HIGH_PRECISION;
   uint8_t ref0 = MMLIB_ENC_AV1_REFERENCE_FRAME_INVALID;

   if (param->p_uncompressed_header_param->allow_screen_content_tools &&
       param->p_uncompressed_header_param->force_integer_mv)
      precision = RENCODE_AV1_MV_PRECISION_FORCE_INTEGER_MV;
   else if (param->p_uncompressed_header_param->allow_high_precision_mv)
      precision = RENCODE_AV1_MV_PRECISION_ALLOW_HIGH_PRECISION;

   cmd_buf->skip_mode_allowed = vcn_enc_skip_mode_allowed(param, skip_frames);
   if (param->p_uncompressed_header_param->reference_select == MMLIB_ENC_AV1_REFERENCE_SELECT_COMPOUND) {
      cmd_buf->skip_mode_present = cmd_buf->skip_mode_allowed;
      /* Skip mode frames must match reference frames */
      if (cmd_buf->skip_mode_allowed) {
         cmd_buf->skip_mode_present =
            param->p_encode_param->references[skip_frames[0]] && param->p_encode_param->references[skip_frames[1]];
      }
   }

   for (uint8_t i = 0; i < 7; i++) {
      if (param->p_encode_param->references[i]) {
         ref0 = i;
         break;
      }
   }

   /* primary_ref_frame can be NONE (7), otherwise it must have the same DPB index as the first ref pic. */
   if (param->p_uncompressed_header_param->primary_reference_frame == MMLIB_ENC_AV1_REFERENCE_FRAME_INVALID)
      cmd_buf->primary_ref_frame = MMLIB_ENC_AV1_REFERENCE_FRAME_INVALID;
   else
      cmd_buf->primary_ref_frame = ref0;

   enc_begin(cmd_buf->enc->cmd.spec_misc_av1);
   enc_cs(param->p_uncompressed_header_param->allow_screen_content_tools ? 1 : 0);
   enc_cs(precision);
   enc_cs(param->p_sequence_header_param->enable_cdef ? 1 : 0);
   if (cmd_buf->enc->vcn_version >= VCN_5_0_0) {
      enc_cs(param->p_uncompressed_header_param->cdef_bits);
      enc_cs(param->p_uncompressed_header_param->cdef_damping_minus3);
      for (uint32_t i = 0; i < RENCODE_AV1_CDEF_MAX_NUM; i++)
         enc_cs(param->p_uncompressed_header_param->cdef_y_pri_strength[i]);
      for (uint32_t i = 0; i < RENCODE_AV1_CDEF_MAX_NUM; i++)
         enc_cs(param->p_uncompressed_header_param->cdef_y_sec_strength[i]);
      for (uint32_t i = 0; i < RENCODE_AV1_CDEF_MAX_NUM; i++)
         enc_cs(param->p_uncompressed_header_param->cdef_uv_pri_strength[i]);
      for (uint32_t i = 0; i < RENCODE_AV1_CDEF_MAX_NUM; i++)
         enc_cs(param->p_uncompressed_header_param->cdef_uv_sec_strength[i]);
      enc_cs(0); /* allow_intrabc */
   }
   enc_cs(param->p_uncompressed_header_param->disable_cdf_update ? 1 : 0);
   enc_cs(param->p_uncompressed_header_param->disable_frame_end_update_cdf ? 1 : 0);
   if (cmd_buf->enc->vcn_version >= VCN_5_0_0) {
      enc_cs(cmd_buf->skip_mode_present ? 0 : 1);
      enc_cs(param->p_uncompressed_header_param->y_dc_delta_q);
      enc_cs(param->p_uncompressed_header_param->u_dc_delta_q);
      enc_cs(param->p_uncompressed_header_param->u_ac_delta_q);
      enc_cs(param->p_uncompressed_header_param->v_dc_delta_q);
      enc_cs(param->p_uncompressed_header_param->v_ac_delta_q);
   } else {
      enc_cs(param->p_encode_param->num_tile_cols * param->p_encode_param->num_tile_rows);
   }
   enc_cs(param->p_encode_param->enable_screen_content_auto_detection ? 1 : 0);
   enc_cs(param->p_encode_param->screen_content_frame_perc_threshold);
   if (cmd_buf->enc->vcn_version < VCN_5_0_0) {
      enc_cs(0xffffffff);
      enc_cs(0xffffffff);
   }
   enc_end();
}

static void
vcn_enc_cdf_default_table_av1(struct cmd_buffer *cmd_buf, mmlib_enc_av1_build_encode_command_input *param, uint64_t va)
{
   uint32_t use_cdf_default =
      cmd_buf->primary_ref_frame == MMLIB_ENC_AV1_REFERENCE_FRAME_INVALID ||
      param->p_uncompressed_header_param->frame_type != MMLIB_ENC_AV1_FRAME_TYPE_INTER_FRAME ||
      param->p_uncompressed_header_param->error_resilient_mode;

   enc_begin(cmd_buf->enc->cmd.cdf_default_table_av1);
   enc_cs(use_cdf_default);
   if (cmd_buf->enc->vcn_version >= VCN_5_0_0) {
      enc_cs(va >> 32);
      enc_cs(va & 0xffffffff);
   } else {
      enc_cs(va & 0xffffffff);
      enc_cs(va >> 32);
   }
   enc_end();
}

static uint32_t
vcn_enc_tile_log2(uint32_t blk_size, uint32_t target)
{
   uint32_t k;
   for (k = 0; (blk_size << k) < target; k++) {}
   return k;
}

static void
vcn_enc_write_delta_q(struct cmd_buffer *cmd_buf, int32_t q)
{
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, !!q, 1);
   if (q)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, q, 7);
}

static void
vcn_enc_bs_instruction(struct cmd_buffer *cmd_buf, uint32_t instruction, uint32_t obu_type)
{
   ac_video_bs_flush_headers(&cmd_buf->bs);

   if (cmd_buf->bs.bits_output) {
      /* must be dword aligned at the end */
      *cmd_buf->copy_start = DIV_ROUND_UP(cmd_buf->bs.bits_output, 32) * 4 + 12;
      *(cmd_buf->copy_start + 2) = cmd_buf->bs.bits_output;
   }

   cmd_buf->copy_start = &cmd_buf->cs.buf[cmd_buf->cs.cdw++];
   enc_cs(instruction);

   if (instruction != RENCODE_HEADER_INSTRUCTION_COPY) {
      *cmd_buf->copy_start = 8;
      if (instruction == RENCODE_AV1_BITSTREAM_INSTRUCTION_OBU_START) {
         *cmd_buf->copy_start += 4;
         enc_cs(obu_type);
      }
   } else {
      /* allocate a dword for number of bits */
      enc_cs(0);
   }

   ac_video_bs_reset(&cmd_buf->bs, NULL, &cmd_buf->cs);
}

static void
vcn_enc_frame_header_av1(struct cmd_buffer *cmd_buf, mmlib_enc_av1_build_encode_command_input *param)
{
   mmlib_enc_av1_sequence_header_param *seq = param->p_sequence_header_param;
   mmlib_enc_av1_uncompressed_header_param *frame = param->p_uncompressed_header_param;
   mmlib_enc_av1_encode_param *enc = param->p_encode_param;
   bool error_resilient_mode = frame->error_resilient_mode;
   bool frame_is_intra = frame->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME || frame->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME;

   enc_begin(cmd_buf->enc->cmd.bitstream_instruction_av1);

   /* obu_frame */
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_OBU_START, RENCODE_OBU_START_TYPE_FRAME);
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_COPY, 0);
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* obu_forbidden_bit */
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, RENCODE_OBU_TYPE_FRAME, 4);
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, cmd_buf->enc->base.param.max_num_temporal_layers > 1 ? 1 : 0, 1); /* obu_extension_flag */
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, 1, 1); /* obu_has_size_field */
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* obu_reserved_1bit */
   if (cmd_buf->enc->base.param.max_num_temporal_layers > 1) {
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, param->p_encode_param->temporal_layer_index, 3);
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 2); /* spatial_id */
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 3); /* reserved_3bits */
   }
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_OBU_SIZE, 0);
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_COPY, 0);

   if (!seq->reduced_still_picture_header) {
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* show_existing_frame */
      switch (frame->frame_type) {
      case MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME:
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 2);
         break;
      case MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME:
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 2, 2);
         break;
      case MMLIB_ENC_AV1_FRAME_TYPE_INTER_FRAME:
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 1, 2);
         break;
      case MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME:
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 3, 2);
         break;
      default:
         UNREACHABLE("invalid frame type");
      }
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->show_frame, 1);
      if (!frame->show_frame)
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->showable_frame, 1);

      if (frame->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME ||
          (frame->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME && frame->show_frame))
         error_resilient_mode = true;
      else
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, error_resilient_mode, 1);
   }

   ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->disable_cdf_update, 1);

   if (seq->force_screen_content_tools == MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_SELECT)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->allow_screen_content_tools, 1);

   if (frame->allow_screen_content_tools && seq->force_integer_mv == MMLIB_ENC_AV1_FORCE_INTEGER_MV_SELECT)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->force_integer_mv, 1);

   if (seq->frame_id_numbers_present_flag)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->current_frame_id,
                                  seq->delta_frame_id_length_minus2 + 2 + seq->additional_frame_id_length_minus1 + 1);

   if (!seq->reduced_still_picture_header && frame->frame_type != MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 1, 1); /* frame_size_override */

   if (seq->enable_order_hint)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->order_hint, seq->order_hint_bits_minus1 + 1);

   if (!frame_is_intra && !error_resilient_mode)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, cmd_buf->primary_ref_frame, 3);

   if (frame->frame_type != MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME &&
       (frame->frame_type != MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME || !frame->show_frame))
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->refresh_frame_flags, 8);

   if ((!frame_is_intra || frame->refresh_frame_flags != 0xff) && error_resilient_mode && seq->enable_order_hint) {
      for (uint32_t i = 0; i < MMLIB_ENC_AV1_NUM_REF_FRAMES; i++)
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->ref_order_hint[i], seq->order_hint_bits_minus1 + 1);
   }

   if (frame_is_intra) {
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, cmd_buf->aligned_width - 1, seq->frame_width_bits_minus1 + 1);
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, cmd_buf->aligned_height - 1, seq->frame_height_bits_minus1 + 1);
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->render_and_frame_size_different, 1);
      if (frame->render_and_frame_size_different) {
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->render_width_minus1, 16);
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->render_height_minus1, 16);
      }
      if (frame->allow_screen_content_tools)
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* allow_intrabc */
   } else {
      bool frame_refs_short_signaling = frame->frame_refs_short_signaling;

      if (!seq->enable_order_hint) {
         frame_refs_short_signaling = false;
      } else {
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame_refs_short_signaling, 1);
         if (frame_refs_short_signaling) {
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->last_frame_idx, 3);
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->gold_frame_idx, 3);
         }
      }

      for (uint32_t i = 0; i < MMLIB_ENC_AV1_REFERENCE_FRAME_MAX; i++) {
         if (!frame_refs_short_signaling)
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->ref_frame_idx[i], 3);
         if (seq->frame_id_numbers_present_flag)
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->delta_frame_id_minus1[i],
                                        seq->delta_frame_id_length_minus2 + 2);
      }

      if (!error_resilient_mode) {
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 1, 1); /* found_ref */
      } else {
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, cmd_buf->aligned_width - 1, seq->frame_width_bits_minus1 + 1);
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, cmd_buf->aligned_height - 1, seq->frame_height_bits_minus1 + 1);
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->render_and_frame_size_different, 1);
         if (frame->render_and_frame_size_different) {
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->render_width_minus1, 16);
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->render_height_minus1, 16);
         }
      }

      if (!frame->allow_screen_content_tools || !frame->force_integer_mv)
         vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_ALLOW_HIGH_PRECISION_MV, 0);

      vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_READ_INTERPOLATION_FILTER, 0);
      vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_COPY, 0);
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* is_motion_mode_switchable */
   }

   if (!seq->reduced_still_picture_header && !frame->disable_cdf_update)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->disable_frame_end_update_cdf, 1);

   if (cmd_buf->enc->vcn_version >= VCN_5_0_0) {
      /* tile_info */
      uint32_t sb_cols = DIV_ROUND_UP(cmd_buf->aligned_width, 64);
      uint32_t sb_rows = DIV_ROUND_UP(cmd_buf->aligned_height, 64);
      uint32_t min_log2_tile_cols = vcn_enc_tile_log2(64, sb_cols);
      uint32_t min_log2_tiles = MAX2(min_log2_tile_cols, vcn_enc_tile_log2(64 * 36, sb_rows * sb_cols));
      uint32_t tile_cols_log2 = vcn_enc_tile_log2(1, enc->num_tile_cols);
      uint32_t tile_rows_log2 = vcn_enc_tile_log2(1, enc->num_tile_rows);
      uint32_t max_log2_tile_cols = vcn_enc_tile_log2(1, MIN2(sb_cols, 64));
      uint32_t max_log2_tile_rows = vcn_enc_tile_log2(1, MIN2(sb_rows, 64));

      ac_video_bs_code_fixed_bits(&cmd_buf->bs, cmd_buf->uniform_tile_spacing, 1);
      if (cmd_buf->uniform_tile_spacing) {
         uint32_t log2val = min_log2_tile_cols;
         while (log2val < max_log2_tile_cols) {
            uint32_t increment_tile_cols_log2 = log2val < tile_cols_log2 ? 1 : 0;
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, increment_tile_cols_log2, 1);
            if (increment_tile_cols_log2 == 1)
               log2val++;
            else
               break;
         }

         log2val = min_log2_tiles > tile_cols_log2 ? min_log2_tiles - tile_cols_log2 : 0;
         while (log2val < max_log2_tile_rows) {
            uint32_t increment_tile_rows_log2 = log2val < tile_rows_log2 ? 1 : 0;
            ac_video_bs_code_fixed_bits(&cmd_buf->bs, increment_tile_rows_log2, 1);
            if (increment_tile_rows_log2 == 1)
               log2val++;
            else
               break;
         }
      } else {
         uint32_t widest_tile_sb = 0;
         uint32_t start_sb = 0;
         for (uint32_t i = 0; i < enc->num_tile_cols; i++) {
            uint32_t max_width = MIN2(sb_cols - start_sb, 64);
            ac_video_bs_code_ns(&cmd_buf->bs, cmd_buf->tile_widths[i] - 1, max_width);
            widest_tile_sb = MAX2(cmd_buf->tile_widths[i], widest_tile_sb);
            start_sb += cmd_buf->tile_widths[i];
         }

         uint32_t max_tile_area_sb;
         if (min_log2_tiles > 0)
            max_tile_area_sb = (sb_rows * sb_cols) >> (min_log2_tiles + 1);
         else
            max_tile_area_sb = sb_rows * sb_cols;

         uint32_t max_tile_height_sb = MAX2(max_tile_area_sb / widest_tile_sb, 1);

         start_sb = 0;
         for (uint32_t i = 0; i < enc->num_tile_rows; i++) {
            uint32_t max_height = MIN2(sb_rows - start_sb, max_tile_height_sb);
            ac_video_bs_code_ns(&cmd_buf->bs, cmd_buf->tile_heights[i] - 1, max_height);
            start_sb += cmd_buf->tile_heights[i];
         }
      }

      if (tile_cols_log2 || tile_rows_log2) {
         vcn_enc_bs_instruction(cmd_buf, RENCODE_V5_AV1_BITSTREAM_INSTRUCTION_CONTEXT_UPDATE_TILE_ID, 0);
         vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_COPY, 0);
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 3, 2); /* tile_size_bytes_minus_1 */
      }

      vcn_enc_bs_instruction(cmd_buf, RENCODE_V5_AV1_BITSTREAM_INSTRUCTION_BASE_Q_IDX, 0);
      vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_COPY, 0);
      vcn_enc_write_delta_q(cmd_buf, frame->y_dc_delta_q);
      if (seq->separate_uv_delta_q)
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 1, 1); /* diff_uv_delta */
      vcn_enc_write_delta_q(cmd_buf, frame->u_dc_delta_q);
      vcn_enc_write_delta_q(cmd_buf, frame->u_ac_delta_q);
      if (seq->separate_uv_delta_q) {
         vcn_enc_write_delta_q(cmd_buf, frame->v_dc_delta_q);
         vcn_enc_write_delta_q(cmd_buf, frame->v_ac_delta_q);
      }
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* using_qmatrix */
   } else {
      vcn_enc_bs_instruction(cmd_buf, RENCODE_V4_AV1_BITSTREAM_INSTRUCTION_TILE_INFO, 0);
      vcn_enc_bs_instruction(cmd_buf, RENCODE_V4_AV1_BITSTREAM_INSTRUCTION_QUANTIZATION_PARAMS, 0);
      vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_COPY, 0);
   }

   ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* segmentation_enable */
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_DELTA_Q_PARAMS, 0);
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_DELTA_LF_PARAMS, 0);
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_LOOP_FILTER_PARAMS, 0);
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_CDEF_PARAMS, 0);
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_READ_TX_MODE, 0);
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_COPY, 0);

   if (!frame_is_intra)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, frame->reference_select, 1);

   if (cmd_buf->skip_mode_allowed)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, cmd_buf->skip_mode_present, 1);

   ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* reduced_tx_set */

   if (!frame_is_intra) {
      for (uint32_t ref = 1/*LAST*/; ref <= 7/*ALTREF*/; ref++)
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0, 1); /* is_global */
   }

   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_TILE_GROUP_OBU, 0);
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_OBU_END, 0);
   vcn_enc_bs_instruction(cmd_buf, RENCODE_AV1_BITSTREAM_INSTRUCTION_END, 0);
   enc_end();
}

static void
vcn_enc_params_av1(struct cmd_buffer *cmd_buf, mmlib_enc_av1_build_encode_command_input *param)
{
   uint32_t ref0_idx = 0xffffffff;
   uint32_t ref1_idx = 0xffffffff;

   if (cmd_buf->enc->vcn_version < VCN_5_0_0)
      return;

   for (uint32_t i = 0; i < MMLIB_ENC_AV1_REFERENCE_FRAME_MAX; i++) {
      if (param->p_encode_param->references[i]) {
         assert(ref0_idx == 0xffffffff || ref1_idx == 0xffffffff);
         if (ref0_idx == 0xffffffff)
            ref0_idx = i;
         else if (ref1_idx == 0xffffffff)
            ref1_idx = i;
      }
   }

   enc_begin(cmd_buf->enc->cmd.enc_params_av1);
   for (uint32_t i = 0; i < RENCODE_AV1_REFS_PER_FRAME; i++) {
      if (ref0_idx == i)
         enc_cs(1);
      else if (ref1_idx == i)
         enc_cs(2);
      else
         enc_cs(0xffffffff);
   }
   enc_cs(ref0_idx);
   enc_cs(ref1_idx);
   enc_cs(param->p_uncompressed_header_param->order_hint);
   enc_end();
}

static void
vcn_enc_rc_per_pic(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_picture_param *param)
{
   bool have_ex = false;
   uint32_t cmd = cmd_buf->enc->cmd.rc_per_pic;

   if (cmd_buf->enc->vcn_version >= VCN_5_0_0) {
      have_ex = true;
   } else if (cmd_buf->enc->vcn_version >= VCN_4_0_0) {
      have_ex = true;
      cmd = cmd_buf->enc->cmd.rc_per_pic_ex;
   } else if (cmd_buf->enc->vcn_version >= VCN_3_0_0) {
      have_ex = cmd_buf->enc->info->vcn_enc_minor_version >= 29;
      if (have_ex)
         cmd = cmd_buf->enc->cmd.rc_per_pic_ex;
   } else if (cmd_buf->enc->vcn_version >= VCN_2_0_0) {
      have_ex = cmd_buf->enc->info->vcn_enc_minor_version >= 18;
      if (have_ex)
         cmd = cmd_buf->enc->cmd.rc_per_pic_ex;
   } else {
      have_ex = cmd_buf->enc->info->vcn_enc_minor_version >= 15;
      if (have_ex)
         cmd = cmd_buf->enc->cmd.rc_per_pic_ex;
   }

   enc_begin(cmd);
   enc_cs(param->qp_i);
   if (have_ex) {
      enc_cs(param->qp_p);
      enc_cs(param->qp_b);
   }
   enc_cs(param->min_qp_i);
   enc_cs(param->max_qp_i);
   if (have_ex) {
      enc_cs(param->min_qp_p);
      enc_cs(param->max_qp_p);
      enc_cs(param->min_qp_b);
      enc_cs(param->max_qp_b);
   }
   enc_cs(param->max_au_size_i);
   if (have_ex) {
      enc_cs(param->max_au_size_p);
      enc_cs(param->max_au_size_b);
   }
   enc_cs(param->enable_filler_data ? 1 : 0);
   enc_cs(param->skip_frame_enable ? 1 : 0);
   enc_cs(param->enforce_hrd ? 1 : 0);
   if (have_ex && cmd_buf->enc->vcn_version >= VCN_3_0_0)
      enc_cs(param->qvbr_quality_level);
   enc_end();
}

static void
vcn_enc_recon_pic(struct cmd_buffer *cmd_buf, struct vcn_enc_dpb_sizes *sizes,
                  uint64_t va, bool preencode)
{
   uint32_t offset = 0;
   uint32_t luma = preencode ? sizes->pre_luma : sizes->luma;
   uint32_t chroma = preencode ? sizes->pre_chroma : sizes->chroma;
   uint32_t pitch = preencode ? sizes->pre_pitch : sizes->pitch;

   if (va) {
      enc_cs(va >> 32);
      enc_cs(va);
      va += luma;
      enc_cs(pitch);
      enc_cs(va >> 32);
      enc_cs(va);
      va += chroma;
      enc_cs(pitch / 2);
      enc_cs(0);
      enc_cs(0);
      enc_cs(0);
      enc_cs(cmd_buf->enc->info->gfx_level >= GFX12 ?
             RENCODE_REC_SWIZZLE_MODE_256B_D_GFX12 : RENCODE_REC_SWIZZLE_MODE_256B_D);
      enc_cs(va >> 32);
      enc_cs(va);
      enc_cs(offset);
      offset += sizes->coloc_cdf_context;
      enc_cs(sizes->cdef_context ? offset : 0);
      offset += sizes->cdef_context;
      enc_cs(offset);
   } else {
      for (uint32_t i = 0; i < 15; i++)
         enc_cs(0);
   }
}

static void
vcn_enc_context(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   uint32_t offset = 0;
   uint32_t swizzle_mode;
   struct vcn_enc_dpb_sizes sizes;

   vcn_enc_query_dpb_sizes(cmd_buf->enc->info, &cmd_buf->enc->base.param,
                           cmd->dpb_width, cmd->dpb_height, &sizes);

   if (cmd_buf->enc->vcn_version >= VCN_5_0_0) {
      swizzle_mode = cmd_buf->enc->info->gfx_level >= GFX12 ?
         RENCODE_REC_SWIZZLE_MODE_256B_D_GFX12 : RENCODE_REC_SWIZZLE_MODE_256B_D;
   } else if (cmd_buf->enc->vcn_version >= VCN_4_0_0) {
      if (cmd_buf->enc->base.param.max_bit_depth == 10)
         swizzle_mode = RENCODE_REC_SWIZZLE_MODE_8x8_1D_THIN_12_24BPP_VCN4;
      else
         swizzle_mode = RENCODE_REC_SWIZZLE_MODE_256B_D;
   } else if (cmd_buf->enc->vcn_version >= VCN_2_0_0) {
      if (cmd_buf->enc->base.param.max_bit_depth == 10)
         swizzle_mode = RENCODE_REC_SWIZZLE_MODE_8x8_1D_THIN_12_24BPP;
      else
         swizzle_mode = RENCODE_REC_SWIZZLE_MODE_256B_S;
   } else {
      swizzle_mode = RENCODE_REC_SWIZZLE_MODE_LINEAR;
   }

   uint32_t search_center_map_offset = offset;
   offset += sizes.search_center_map;

   uint32_t session_context_offset = offset;
   offset += sizes.session_context;

   uint32_t pre_input_offset = offset;
   offset += 3 * sizes.pre_input;

   enc_begin(cmd_buf->enc->cmd.ctx);
   if (cmd_buf->enc->vcn_version >= VCN_5_0_0) {
      uint64_t recons[RENCODE_MAX_NUM_RECONSTRUCTED_PICTURES] = {0};
      uint64_t pre_recons[RENCODE_MAX_NUM_RECONSTRUCTED_PICTURES] = {0};
      uint32_t recon_idx = 0;

      recons[recon_idx] = cmd->recon_va;
      pre_recons[recon_idx++] = cmd->preencode.recon_va;
      for (uint32_t i = 0; i < ARRAY_SIZE(cmd->ref0_va); i++) {
         if (cmd->ref0_va[i]) {
            recons[recon_idx] = cmd->ref0_va[i];
            pre_recons[recon_idx++] = cmd->preencode.ref0_va[i];
         }
      }
      for (uint32_t i = 0; i < ARRAY_SIZE(cmd->ref1_va); i++) {
         if (cmd->ref1_va[i]) {
            recons[recon_idx] = cmd->ref1_va[i];
            pre_recons[recon_idx++] = cmd->preencode.ref1_va[i];
         }
      }

      if (cmd->context_va) {
         enc_cs(cmd->context_va >> 32);
         enc_cs(cmd->context_va);
      } else {
         enc_cs(0);
         enc_cs(0);
      }
      enc_cs(recon_idx);
      for (uint32_t i = 0; i < RENCODE_MAX_NUM_RECONSTRUCTED_PICTURES; i++)
         vcn_enc_recon_pic(cmd_buf, &sizes, recons[i], false);
      for (uint32_t i = 0; i < RENCODE_MAX_NUM_RECONSTRUCTED_PICTURES; i++)
         vcn_enc_recon_pic(cmd_buf, &sizes, pre_recons[i], true);
      enc_cs(sizes.pre_pitch);
      enc_cs(sizes.pre_pitch / 2);
      enc_cs(sizes.pre_input ? pre_input_offset : 0);
      enc_cs(sizes.pre_input ? pre_input_offset + sizes.pre_input : 0);
      enc_cs(sizes.pre_input ? pre_input_offset + 2 * sizes.pre_input : 0);
      enc_cs(session_context_offset);
   } else {
      uint32_t recon_offset = offset;

      enc_cs(cmd->context_va >> 32);
      enc_cs(cmd->context_va);
      enc_cs(swizzle_mode);
      enc_cs(sizes.pitch);
      enc_cs(sizes.pitch);
      enc_cs(cmd->num_refs);
      for (uint32_t i = 0; i < RENCODE_MAX_NUM_RECONSTRUCTED_PICTURES; i++) {
         if (i < cmd->num_refs) {
            enc_cs(offset);
            offset += sizes.luma;
            enc_cs(offset);
            offset += sizes.chroma;
            if (cmd_buf->enc->vcn_version >= VCN_4_0_0) {
               enc_cs(sizes.coloc_cdf_context ? offset : 0);
               offset += sizes.coloc_cdf_context;
               enc_cs(sizes.cdef_context ? offset : 0);
               offset += sizes.cdef_context;
            }
            if (sizes.pre_luma) {
               offset += sizes.pre_luma + sizes.pre_chroma;
               if (cmd_buf->enc->vcn_version >= VCN_4_0_0)
                  offset += sizes.coloc_cdf_context + sizes.cdef_context;
            }
         } else {
            enc_cs(0);
            enc_cs(0);
            if (cmd_buf->enc->vcn_version >= VCN_4_0_0) {
               enc_cs(0);
               enc_cs(0);
            }
         }
      }
      if (cmd_buf->enc->vcn_version >= VCN_3_0_0 && cmd_buf->enc->vcn_version < VCN_4_0_0)
         enc_cs(session_context_offset);
      enc_cs(sizes.pre_pitch);
      enc_cs(sizes.pre_pitch);
      for (uint32_t i = 0; i < RENCODE_MAX_NUM_RECONSTRUCTED_PICTURES; i++) {
         if (i < cmd->num_refs && sizes.pre_luma) {
            recon_offset += sizes.luma + sizes.chroma;
            if (cmd_buf->enc->vcn_version >= VCN_4_0_0)
               recon_offset += sizes.coloc_cdf_context + sizes.cdef_context;
            enc_cs(recon_offset);
            recon_offset += sizes.pre_luma;
            enc_cs(recon_offset);
            recon_offset += sizes.pre_chroma;
            if (cmd_buf->enc->vcn_version >= VCN_4_0_0) {
               enc_cs(sizes.coloc_cdf_context ? recon_offset : 0);
               recon_offset += sizes.coloc_cdf_context;
               enc_cs(sizes.cdef_context ? recon_offset : 0);
               recon_offset += sizes.cdef_context;
            }
         } else {
            enc_cs(0);
            enc_cs(0);
            if (cmd_buf->enc->vcn_version >= VCN_4_0_0) {
               enc_cs(0);
               enc_cs(0);
            }
         }
      }
      if (cmd_buf->enc->vcn_version >= VCN_3_0_0) {
         enc_cs(sizes.pre_input ? pre_input_offset : 0);
         enc_cs(sizes.pre_input ? pre_input_offset + sizes.pre_input : 0);
         enc_cs(sizes.pre_input ? pre_input_offset + 2 * sizes.pre_input : 0);
         enc_cs(search_center_map_offset);
         if (cmd_buf->enc->vcn_version >= VCN_4_0_0)
            enc_cs(session_context_offset);
         else
            enc_cs(0);
         if (cmd_buf->enc->vcn_version >= VCN_3_0_0 && cmd_buf->enc->vcn_version < VCN_4_0_0)
            enc_cs(0);
      } else {
         enc_cs(sizes.pre_input ? pre_input_offset : 0);
         enc_cs(sizes.pre_input ? pre_input_offset + sizes.pre_input : 0);
         enc_cs(search_center_map_offset);
         if (cmd_buf->enc->vcn_version >= VCN_2_0_0) {
            enc_cs(sizes.pre_input ? pre_input_offset : 0);
            enc_cs(sizes.pre_input ? pre_input_offset + sizes.pre_input : 0);
            enc_cs(sizes.pre_input ? pre_input_offset + 2 * sizes.pre_input : 0);
         }
      }
   }
   enc_end();
}

static void
vcn_enc_metadata(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   if (cmd_buf->enc->vcn_version < VCN_5_0_0)
      return;

   enc_begin(cmd_buf->enc->cmd.metadata);
   enc_cs(cmd->context_va >> 32);
   enc_cs(cmd->context_va);
   enc_cs(0); /* two_pass_search_center_map_offset */
   enc_end();
}

static void
vcn_enc_bitstream(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   enc_begin(cmd_buf->enc->cmd.bitstream);
   enc_cs(RENCODE_REC_SWIZZLE_MODE_LINEAR);
   enc_cs(cmd->bitstream_va >> 32);
   enc_cs(cmd->bitstream_va);
   enc_cs(cmd->bitstream_size);
   enc_cs(0); /* video_bitstream_buffer_data_offset */
   enc_end();
}

static void
vcn_enc_feedback(struct cmd_buffer *cmd_buf, uint64_t feedback_va)
{
   enc_begin(cmd_buf->enc->cmd.feedback);
   enc_cs(RENCODE_FEEDBACK_BUFFER_MODE_LINEAR);
   enc_cs(feedback_va >> 32);
   enc_cs(feedback_va);
   enc_cs(1); /* feedback_buffer_size */
   enc_cs(64); /* feedback_buffer_data_size */
   enc_end();
}

static void
vcn_enc_statistics(struct cmd_buffer *cmd_buf, uint64_t statistics_va)
{
   enc_begin(cmd_buf->enc->cmd.enc_statistics);
   enc_cs(statistics_va ? RENCODE_STATISTICS_TYPE_0 : RENCODE_STATISTICS_TYPE_NONE);
   enc_cs(statistics_va >> 32);
   enc_cs(statistics_va);
   enc_end();
}

static void
vcn_enc_intra_refresh(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   uint32_t mode;
   uint32_t offset;
   uint32_t size;

   switch (cmd_buf->enc->base.param.codec) {
   case AC_VIDEO_CODEC_AVC:
      mode = cmd->codec_param.avc.p_encode_param->intra_refresh_mode;
      offset = cmd->codec_param.avc.p_encode_param->intra_refresh_offset;
      size = cmd->codec_param.avc.p_encode_param->intra_refresh_size;
      break;
   case AC_VIDEO_CODEC_HEVC:
      mode = cmd->codec_param.hevc.p_encode_param->intra_refresh_mode;
      offset = cmd->codec_param.hevc.p_encode_param->intra_refresh_offset;
      size = cmd->codec_param.hevc.p_encode_param->intra_refresh_size;
      break;
   case AC_VIDEO_CODEC_AV1:
      mode = cmd->codec_param.av1.p_encode_param->intra_refresh_mode;
      offset = cmd->codec_param.av1.p_encode_param->intra_refresh_offset;
      size = cmd->codec_param.av1.p_encode_param->intra_refresh_size;
      break;
   default:
      UNREACHABLE("invalid codec");
   }

   enc_begin(cmd_buf->enc->cmd.intra_refresh);
   enc_cs(mode);
   enc_cs(offset);
   enc_cs(size);
   enc_end();
}

static void
vcn_enc_qp_map_input(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   uint32_t texel_size = cmd_buf->enc->base.param.codec == AC_VIDEO_CODEC_AVC ? 16 : 64;

   ac_vcn_sq_header(&cmd_buf->cs, &cmd_buf->sq, RADEON_VCN_ENGINE_TYPE_COMMON);

   struct rvcn_cmn_engine_ib_package *ib_header =
      (struct rvcn_cmn_engine_ib_package *)&(cmd_buf->cs.buf[cmd_buf->cs.cdw]);
   ib_header->package_size =
      sizeof(struct rvcn_cmn_engine_ib_package) + sizeof(struct rvcn_cmn_engine_op_resolveinputparamlayout);
   cmd_buf->cs.cdw++;
   ib_header->package_type = RADEON_VCN_IB_COMMON_OP_RESOLVEINPUTPARAMLAYOUT;
   cmd_buf->cs.cdw++;

   struct rvcn_cmn_engine_op_resolveinputparamlayout *resolve_input =
      (struct rvcn_cmn_engine_op_resolveinputparamlayout *)&(cmd_buf->cs.buf[cmd_buf->cs.cdw]);
   resolve_input->map_type = RADEON_VCN_RESOLVE_INPUT_PARAM_LAYOUT_TYPE_QPMAP_INT16;
   resolve_input->map_width = DIV_ROUND_UP(cmd_buf->aligned_width, texel_size);
   resolve_input->map_height = DIV_ROUND_UP(cmd_buf->aligned_height, texel_size);
   resolve_input->input_buffer_address_lo = cmd->qp_map_surface.planes[0].va;
   resolve_input->input_buffer_address_hi = cmd->qp_map_surface.planes[0].va >> 32;
   resolve_input->input_buffer_pitch = cmd->qp_map_surface.planes[0].surf->u.gfx9.surf_pitch;
   resolve_input->input_buffer_swizzle_mode = 0;
   resolve_input->output_buffer_address_lo = cmd->scratch_va;
   resolve_input->output_buffer_address_hi = cmd->scratch_va >> 32;

   cmd_buf->cs.cdw += sizeof(*resolve_input) / 4;
   ac_vcn_sq_tail(&cmd_buf->cs, &cmd_buf->sq);
}

static void
vcn_enc_qp_map(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   uint32_t type;

   switch (cmd_buf->enc->base.param.codec) {
   case AC_VIDEO_CODEC_AVC:
      type = cmd->codec_param.avc.p_encode_param->qp_map_type;
      break;
   case AC_VIDEO_CODEC_HEVC:
      type = cmd->codec_param.hevc.p_encode_param->qp_map_type;
      /* Enable cu_qp_delta on old FW */
      if (cmd->rc_method == MMLIB_ENC_RATE_CONTROL_METHOD_NONE &&
          cmd->codec_param.hevc.p_pps_param->cu_qp_delta_enabled_flag &&
          !vcn_enc_has_cu_qp_delta(cmd_buf->enc->info))
         type = RENCODE_QP_MAP_TYPE_DELTA;
      break;
   case AC_VIDEO_CODEC_AV1:
      type = cmd->codec_param.av1.p_encode_param->qp_map_type;
      break;
   default:
      UNREACHABLE("invalid codec");
   }

   /* Only support delta map */
   if (type)
      type = RENCODE_QP_MAP_TYPE_DELTA;

   /* Delta only works with no rate control on VCN < 5 */
   if (cmd_buf->enc->vcn_version < VCN_5_0_0 && type && cmd->rc_method != MMLIB_ENC_RATE_CONTROL_METHOD_NONE)
      type = RENCODE_QP_MAP_TYPE_MAP_PA;

   enc_begin(cmd_buf->enc->cmd.enc_qp_map);
   enc_cs(type);
   if (cmd_buf->enc->vcn_version >= VCN_5_0_0) {
      enc_cs(cmd->scratch_va >> 32);
      enc_cs(cmd->scratch_va);
      enc_cs(0);
   } else {
      const struct radeon_surf *surf = cmd->qp_map_surface.planes[0].surf;
      enc_cs(cmd->qp_map_surface.planes[0].va >> 32);
      enc_cs(cmd->qp_map_surface.planes[0].va);
      enc_cs(surf ? surf->u.gfx9.surf_pitch : 0);
   }
   enc_end();
}

static void
vcn_enc_input_format(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd,
                     mmlib_enc_color_format_conversion_param *efc)
{
   uint32_t bit_depth = RENCODE_COLOR_BIT_DEPTH_8_BIT;
   uint32_t packing_format = RENCODE_COLOR_PACKING_FORMAT_NV12;
   uint32_t chroma_subsampling = RENCODE_CHROMA_SUBSAMPLING_4_2_0;
   uint32_t color_space = RENCODE_COLOR_SPACE_YUV;
   uint32_t color_volume = RENCODE_COLOR_VOLUME_G22_BT709;

   switch (cmd->encode_surface.format) {
   case PIPE_FORMAT_P010:
      bit_depth = RENCODE_COLOR_BIT_DEPTH_10_BIT;
      packing_format = RENCODE_COLOR_PACKING_FORMAT_P010;
      chroma_subsampling = RENCODE_CHROMA_SUBSAMPLING_4_2_0;
      color_space = RENCODE_COLOR_SPACE_YUV;
      break;
   case PIPE_FORMAT_B8G8R8A8_UNORM:
   case PIPE_FORMAT_B8G8R8X8_UNORM:
      bit_depth = RENCODE_COLOR_BIT_DEPTH_8_BIT;
      packing_format = RENCODE_COLOR_PACKING_FORMAT_A8R8G8B8;
      chroma_subsampling = RENCODE_CHROMA_SUBSAMPLING_4_4_4;
      color_space = RENCODE_COLOR_SPACE_RGB;
      break;
   case PIPE_FORMAT_R8G8B8A8_UNORM:
   case PIPE_FORMAT_R8G8B8X8_UNORM:
      bit_depth = RENCODE_COLOR_BIT_DEPTH_8_BIT;
      packing_format = RENCODE_COLOR_PACKING_FORMAT_A8B8G8R8;
      chroma_subsampling = RENCODE_CHROMA_SUBSAMPLING_4_4_4;
      color_space = RENCODE_COLOR_SPACE_RGB;
      break;
   case PIPE_FORMAT_B10G10R10A2_UNORM:
   case PIPE_FORMAT_B10G10R10X2_UNORM:
      bit_depth = RENCODE_COLOR_BIT_DEPTH_10_BIT;
      packing_format = RENCODE_COLOR_PACKING_FORMAT_A2R10G10B10;
      chroma_subsampling = RENCODE_CHROMA_SUBSAMPLING_4_4_4;
      color_space = RENCODE_COLOR_SPACE_RGB;
      break;
   case PIPE_FORMAT_R10G10B10A2_UNORM:
   case PIPE_FORMAT_R10G10B10X2_UNORM:
      bit_depth = RENCODE_COLOR_BIT_DEPTH_10_BIT;
      packing_format = RENCODE_COLOR_PACKING_FORMAT_A2B10G10R10;
      chroma_subsampling = RENCODE_CHROMA_SUBSAMPLING_4_4_4;
      color_space = RENCODE_COLOR_SPACE_RGB;
      break;
   default:
      break;
   }

   if (efc && efc->color_format_conversion_formats == MMLIB_ENC_COLOR_FORMAT_CONVERSION_G2084BT2020_TO_G2084BT2020)
      color_volume = RENCODE_COLOR_VOLUME_G2084_BT2020;

   enc_begin(cmd_buf->enc->cmd.input_format);
   enc_cs(color_volume);
   enc_cs(color_space);
   enc_cs(RENCODE_COLOR_RANGE_FULL);
   enc_cs(chroma_subsampling);
   enc_cs(RENCODE_CHROMA_LOCATION_INTERSTITIAL);
   enc_cs(bit_depth);
   enc_cs(packing_format);
   enc_end();
}

static void
vcn_enc_output_format(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd,
                      mmlib_enc_color_format_conversion_param *efc)
{
   uint32_t bit_depth = RENCODE_COLOR_BIT_DEPTH_8_BIT;
   uint32_t color_volume = RENCODE_COLOR_VOLUME_G22_BT709;
   uint32_t color_range = RENCODE_COLOR_RANGE_FULL;
   uint32_t chroma_location = RENCODE_CHROMA_LOCATION_INTERSTITIAL;

   if (cmd_buf->enc->base.param.max_bit_depth == 10)
      bit_depth = RENCODE_COLOR_BIT_DEPTH_10_BIT;

   if (efc) {
      if (efc->color_format_conversion_formats == MMLIB_ENC_COLOR_FORMAT_CONVERSION_G2084BT2020_TO_G2084BT2020)
         color_volume = RENCODE_COLOR_VOLUME_G2084_BT2020;
      color_range = efc->output_color_integer_range;
      chroma_location = efc->output_chroma_location;
   }

   enc_begin(cmd_buf->enc->cmd.output_format);
   enc_cs(color_volume);
   enc_cs(color_range);
   if (cmd_buf->enc->vcn_version >= VCN_5_0_0)
      enc_cs(RENCODE_CHROMA_SUBSAMPLING_4_2_0);
   enc_cs(chroma_location);
   enc_cs(bit_depth);
   enc_end();
}

static void
vcn_enc_op_init(struct cmd_buffer *cmd_buf)
{
   enc_begin(RENCODE_IB_OP_INITIALIZE);
   enc_end();
}

static void
vcn_enc_op_preset(struct cmd_buffer *cmd_buf, mmlib_enc_speed_quality_preset preset)
{
   uint32_t cmd;

   switch (preset) {
   case MMLIB_ENC_SPEED_QUALITY_PRESET_SPEED:
      cmd = RENCODE_IB_OP_SET_SPEED_ENCODING_MODE;
      break;
   case MMLIB_ENC_SPEED_QUALITY_PRESET_QUALITY:
      cmd = RENCODE_IB_OP_SET_QUALITY_ENCODING_MODE;
      break;
   case MMLIB_ENC_SPEED_QUALITY_PRESET_HIGH_QUALITY:
      cmd = RENCODE_IB_OP_SET_HIGH_QUALITY_ENCODING_MODE;
      break;
   case MMLIB_ENC_SPEED_QUALITY_PRESET_BALANCED:
   default:
      cmd = RENCODE_IB_OP_SET_BALANCE_ENCODING_MODE;
      break;
   };

   enc_begin(cmd);
   enc_end();
}

static void
vcn_enc_op_encode(struct cmd_buffer *cmd_buf)
{
   enc_begin(RENCODE_IB_OP_ENCODE);
   enc_end();
}

static int
vcn_enc_build_init_cmd(struct ac_video_enc *encoder, struct ac_video_enc_init_cmd *cmd)
{
   struct ac_vcn_encoder *enc = (struct ac_vcn_encoder *)encoder;

   struct cmd_buffer cmd_buf = {
      .enc = enc,
      .cs = {
         .max_dw = encoder->max_cmd_dw,
         .buf = cmd->cmd_buffer,
      },
      .aligned_width = cmd->aligned_width,
      .aligned_height = cmd->aligned_height,
   };

   ac_vcn_sq_header(&cmd_buf.cs, &cmd_buf.sq, RADEON_VCN_ENGINE_TYPE_ENCODE);

   vcn_enc_session_info(&cmd_buf, cmd->session_va);
   vcn_enc_task_info(&cmd_buf, 0, 0);

   if (cmd->initialize) {
      vcn_enc_op_init(&cmd_buf);
      vcn_enc_session_init(&cmd_buf);
   }

   if (cmd->config) {
      vcn_enc_quality_params(&cmd_buf, cmd->config->p_session_param);
      vcn_enc_rc_session_init(&cmd_buf, cmd->config->p_session_param);
      vcn_enc_layer_control(&cmd_buf, cmd->config);
      for (uint32_t i = 0; i < cmd->config->num_layer_configurations; i++) {
         vcn_enc_layer_select(&cmd_buf, i);
         vcn_enc_rc_layer_init(&cmd_buf, cmd->config->pp_layer_param[i]);
      }
      for (uint32_t i = 0; i < cmd->config->num_picture_configurations; i++) {
         vcn_enc_layer_select(&cmd_buf, i);
         vcn_enc_rc_per_pic(&cmd_buf, cmd->config->pp_picture_param[i]);
      }
   }

   ac_vcn_sq_tail(&cmd_buf.cs, &cmd_buf.sq);

   *cmd_buf.task_size = cmd_buf.total_task_size;
   cmd->out.cmd_dw = cmd_buf.cs.cdw;
   return 0;
}

static int
vcn_enc_build_encode_cmd(struct ac_video_enc *encoder, struct ac_video_enc_encode_cmd *cmd)
{
   struct ac_vcn_encoder *enc = (struct ac_vcn_encoder *)encoder;
   bool initialize;
   uint32_t task_id;
   uint32_t temporal_id;
   uint32_t encode_latency;
   mmlib_enc_speed_quality_preset preset;
   mmlib_enc_rate_quality_control_config *rc_config = NULL;
   mmlib_enc_color_format_conversion_param *efc = NULL;

   struct cmd_buffer cmd_buf = {
      .enc = enc,
      .cs = {
         .max_dw = encoder->max_cmd_dw,
         .buf = cmd->cmd_buffer,
      },
      .padding_width = cmd->padding_width,
      .padding_height = cmd->padding_height,
   };

   switch (enc->base.param.codec) {
   case AC_VIDEO_CODEC_AVC:
      initialize = cmd->codec_param.avc.p_encode_param->initialize;
      task_id = cmd->codec_param.avc.p_encode_param->task_id;
      temporal_id = cmd->codec_param.avc.p_slice_header_param->temporal_id;
      encode_latency = cmd->codec_param.avc.p_encode_param->encode_latency;
      preset = cmd->codec_param.avc.p_encode_param->speed_quality_preset;
      rc_config = cmd->codec_param.avc.p_encode_param->p_rate_quality_control_config;
      efc = cmd->codec_param.avc.p_encode_param->p_color_format_conversion_param;
      cmd_buf.aligned_width = (cmd->codec_param.avc.p_encode_param->pic_width_in_mbs_minus1 + 1) * 16;
      cmd_buf.aligned_height = (cmd->codec_param.avc.p_encode_param->pic_height_in_map_units_minus1 + 1) * 16;
      break;
   case AC_VIDEO_CODEC_HEVC:
      initialize = cmd->codec_param.hevc.p_encode_param->initialize;
      task_id = cmd->codec_param.hevc.p_encode_param->task_id;
      temporal_id = cmd->codec_param.hevc.p_slice_header_param->temporal_id;
      encode_latency = cmd->codec_param.hevc.p_encode_param->encode_latency;
      preset = cmd->codec_param.hevc.p_encode_param->speed_quality_preset;
      rc_config = cmd->codec_param.hevc.p_encode_param->p_rate_quality_control_config;
      efc = cmd->codec_param.hevc.p_encode_param->p_color_format_conversion_param;
      cmd_buf.aligned_width = cmd->codec_param.hevc.p_encode_param->pic_width_in_luma_samples;
      cmd_buf.aligned_height = cmd->codec_param.hevc.p_encode_param->pic_height_in_luma_samples;
      break;
   case AC_VIDEO_CODEC_AV1:
      initialize = cmd->codec_param.av1.p_encode_param->initialize;
      task_id = cmd->codec_param.av1.p_encode_param->task_id;
      temporal_id = cmd->codec_param.av1.p_encode_param->temporal_layer_index;
      encode_latency = cmd->codec_param.av1.p_encode_param->encode_latency;
      preset = cmd->codec_param.av1.p_encode_param->speed_quality_preset;
      rc_config = cmd->codec_param.av1.p_encode_param->p_rate_quality_control_config;
      efc = cmd->codec_param.av1.p_encode_param->p_color_format_conversion_param;
      cmd_buf.aligned_width = cmd->codec_param.av1.p_encode_param->frame_width;
      cmd_buf.aligned_height = cmd->codec_param.av1.p_encode_param->frame_height;
      break;
   default:
      UNREACHABLE("invalid codec");
   }

   if (cmd->scratch_va && cmd->qp_map_surface.planes[0].surf)
      vcn_enc_qp_map_input(&cmd_buf, cmd);

   ac_vcn_sq_header(&cmd_buf.cs, &cmd_buf.sq, RADEON_VCN_ENGINE_TYPE_ENCODE);

   vcn_enc_session_info(&cmd_buf, cmd->session_va);
   vcn_enc_task_info(&cmd_buf, task_id, cmd->feedback_va);
   if (initialize)
      vcn_enc_op_init(&cmd_buf);
   vcn_enc_session_init(&cmd_buf);
   vcn_enc_latency(&cmd_buf, encode_latency);

   if (rc_config) {
      if (rc_config->p_session_param) {
         vcn_enc_quality_params(&cmd_buf, rc_config->p_session_param);
         vcn_enc_rc_session_init(&cmd_buf, rc_config->p_session_param);
      }
      vcn_enc_layer_control(&cmd_buf, rc_config);
      for (uint32_t i = 0; i < rc_config->num_layer_configurations; i++) {
         vcn_enc_layer_select(&cmd_buf, i);
         vcn_enc_rc_layer_init(&cmd_buf, rc_config->pp_layer_param[i]);
      }
      for (uint32_t i = 0; i < rc_config->num_picture_configurations; i++) {
         vcn_enc_layer_select(&cmd_buf, i);
         vcn_enc_rc_per_pic(&cmd_buf, rc_config->pp_picture_param[i]);
      }
   }

   if (encoder->param.codec == AC_VIDEO_CODEC_AVC) {
      vcn_enc_slice_control_avc(&cmd_buf, cmd->codec_param.avc.p_encode_param);
      vcn_enc_spec_misc_avc(&cmd_buf, &cmd->codec_param.avc);
      vcn_enc_deblocking_filter_avc(&cmd_buf, &cmd->codec_param.avc);
      if (!vcn_enc_slice_header_avc(&cmd_buf, &cmd->codec_param.avc))
         return 1;
      vcn_enc_params_avc(&cmd_buf, &cmd->codec_param.avc);
   } else if (encoder->param.codec == AC_VIDEO_CODEC_HEVC) {
      vcn_enc_slice_control_hevc(&cmd_buf, cmd->codec_param.hevc.p_encode_param);
      vcn_enc_spec_misc_hevc(&cmd_buf, &cmd->codec_param.hevc);
      vcn_enc_deblocking_filter_hevc(&cmd_buf, &cmd->codec_param.hevc);
      if (!vcn_enc_slice_header_hevc(&cmd_buf, &cmd->codec_param.hevc))
         return 1;
      vcn_enc_params_hevc(&cmd_buf, &cmd->codec_param.hevc);
   } else if (encoder->param.codec == AC_VIDEO_CODEC_AV1) {
      vcn_enc_tile_config_av1(&cmd_buf, cmd->codec_param.av1.p_encode_param);
      vcn_enc_spec_misc_av1(&cmd_buf, &cmd->codec_param.av1);
      vcn_enc_cdf_default_table_av1(&cmd_buf, &cmd->codec_param.av1, cmd->av1_cdf_table_va);
      vcn_enc_frame_header_av1(&cmd_buf, &cmd->codec_param.av1);
      vcn_enc_params_av1(&cmd_buf, &cmd->codec_param.av1);
   }

   vcn_enc_layer_select(&cmd_buf, temporal_id);
   vcn_enc_params(&cmd_buf, cmd);
   vcn_enc_context(&cmd_buf, cmd);
   vcn_enc_metadata(&cmd_buf, cmd);
   vcn_enc_bitstream(&cmd_buf, cmd);
   vcn_enc_feedback(&cmd_buf, cmd->feedback_va);
   vcn_enc_statistics(&cmd_buf, cmd->statistics_va);
   vcn_enc_intra_refresh(&cmd_buf, cmd);
   vcn_enc_qp_map(&cmd_buf, cmd);

   if (enc->vcn_version >= VCN_2_0_0) {
      vcn_enc_input_format(&cmd_buf, cmd, efc);
      vcn_enc_output_format(&cmd_buf, cmd, efc);
   }

   vcn_enc_op_preset(&cmd_buf, preset);
   vcn_enc_op_encode(&cmd_buf);

   ac_vcn_sq_tail(&cmd_buf.cs, &cmd_buf.sq);

   *cmd_buf.task_size = cmd_buf.total_task_size;
   cmd->out.cmd_dw = cmd_buf.cs.cdw;
   return 0;
}

static int
vcn_enc_query_encode_cmd_scratch(struct ac_video_enc *encoder, struct ac_video_enc_scratch *scratch)
{
   struct ac_vcn_encoder *enc = (struct ac_vcn_encoder *)encoder;
   mmlib_enc_qp_map_type qp_map;
   uint32_t aligned_width;
   uint32_t aligned_height;

   scratch->out.scratch_size = 0;

   switch (enc->base.param.codec) {
   case AC_VIDEO_CODEC_AVC:
      qp_map = scratch->cmd->codec_param.avc.p_encode_param->qp_map_type;
      aligned_width = (scratch->cmd->codec_param.avc.p_encode_param->pic_width_in_mbs_minus1 + 1) * 16;
      aligned_height = (scratch->cmd->codec_param.avc.p_encode_param->pic_height_in_map_units_minus1 + 1) * 16;
      break;
   case AC_VIDEO_CODEC_HEVC:
      qp_map = scratch->cmd->codec_param.hevc.p_encode_param->qp_map_type;
      aligned_width = scratch->cmd->codec_param.hevc.p_encode_param->pic_width_in_luma_samples;
      aligned_height = scratch->cmd->codec_param.hevc.p_encode_param->pic_height_in_luma_samples;
      break;
   case AC_VIDEO_CODEC_AV1:
      qp_map = scratch->cmd->codec_param.av1.p_encode_param->qp_map_type;
      aligned_width = scratch->cmd->codec_param.av1.p_encode_param->frame_width;
      aligned_height = scratch->cmd->codec_param.av1.p_encode_param->frame_height;
      break;
   default:
      UNREACHABLE("invalid codec");
   }

   if (enc->vcn_version >= VCN_5_0_0 && qp_map != MMLIB_ENC_QP_MAP_TYPE_NONE) {
      uint32_t texel_size = enc->base.param.codec == AC_VIDEO_CODEC_AVC ? 16 : 64;
      uint32_t w = DIV_ROUND_UP(aligned_width, texel_size);
      uint32_t h = DIV_ROUND_UP(aligned_height, texel_size);

      scratch->out.scratch_size = align(w, 2) * h * sizeof(int16_t);
   }

   return 0;
}

static uint32_t
get_context_size(const struct radeon_info *info, struct ac_video_enc_session_param *param)
{
   uint32_t size = 0;
   struct vcn_enc_dpb_sizes sizes;

   if (info->vcn_ip_version < VCN_5_0_0)
      return 0;

   vcn_enc_query_dpb_sizes(info, param, param->max_width, param->max_height, &sizes);

   size += sizes.session_context;

   if (param->preencode) {
      size += sizes.pre_input * 3;
      size += sizes.search_center_map;
   }

   return size;
}

uint32_t
ac_vcn_enc_dpb_size(const struct radeon_info *info, struct ac_video_enc_session_param *param)
{
   uint32_t size = 0;
   struct vcn_enc_dpb_sizes sizes;

   vcn_enc_query_dpb_sizes(info, param, param->max_width, param->max_height, &sizes);

   size += sizes.luma * param->max_num_ref;
   size += sizes.chroma * param->max_num_ref;

   if (info->vcn_ip_version < VCN_5_0_0) {
      size += sizes.session_context;
      if (param->preencode) {
         size += sizes.search_center_map;
         size += sizes.pre_input * 3;
         size += sizes.pre_luma * param->max_num_ref;
         size += sizes.pre_chroma * param->max_num_ref;
         size += sizes.coloc_cdf_context * param->max_num_ref;
         size += sizes.cdef_context * param->max_num_ref;
      }
   } else {
      size += RENCODE_MAX_METADATA_BUFFER_SIZE_PER_FRAME * param->max_num_ref;
   }

   size += sizes.coloc_cdf_context * param->max_num_ref;
   size += sizes.cdef_context * param->max_num_ref;

   return size;
}

void
ac_vcn_enc_read_feedback(const struct radeon_info *info, struct ac_video_enc_feedback *feedback)
{
   uint32_t *fb = feedback->feedback_ptr;
   feedback->out.task_id = fb[0];
   feedback->out.status = fb[3];
   feedback->out.bitstream_size = fb[6] - fb[8];
}

void
ac_vcn_enc_read_statistics(const struct radeon_info *info, struct ac_video_enc_statistics *statistics)
{
   rvcn_encode_stats_type_0_t *stats = statistics->statistics_ptr;
   statistics->out.min_qp = stats->qp_min_ctb;
   statistics->out.max_qp = stats->qp_max_ctb;
   statistics->out.average_qp = stats->qp_avg_ctb;
   statistics->out.intra_pixels = stats->pix_intra;
   statistics->out.inter_pixels = stats->pix_inter;
   statistics->out.skipped_pixels = stats->pix_skip;
   if (statistics->codec != AC_VIDEO_CODEC_AV1 || info->vcn_ip_version >= VCN_5_0_0)
      statistics->out.inter_pixels += stats->pix_skip;
}

struct ac_video_enc *
ac_vcn_create_video_encoder(const struct radeon_info *info, struct ac_video_enc_session_param *param)
{
   struct ac_vcn_encoder *enc = CALLOC_STRUCT(ac_vcn_encoder);
   if (!enc)
      return NULL;

   enc->info = info;
   enc->vcn_version = info->vcn_ip_version;
   ac_vcn_enc_init_cmds(&enc->cmd, enc->vcn_version);

   uint32_t minor_version = 0;

   if (enc->vcn_version < VCN_2_0_0)
      minor_version = 15;
   else if (enc->vcn_version < VCN_3_0_0)
      minor_version = 24;
   else if (enc->vcn_version < VCN_4_0_0)
      minor_version = 33;
   else if (enc->vcn_version < VCN_5_0_0)
      minor_version = 24;
   else
      minor_version = 12;

   minor_version = MIN2(minor_version, info->vcn_enc_minor_version);
   enc->iface_version =
      (1 << RENCODE_IF_MAJOR_VERSION_SHIFT) | (minor_version << RENCODE_IF_MINOR_VERSION_SHIFT);

   enc->base.ip_type = AMD_IP_VCN_ENC;
   enc->base.param = *param;
   enc->base.max_cmd_dw = enc->vcn_version >= VCN_5_0_0 ? 1512 : 1024;
   enc->base.context_size = get_context_size(info, param);
   enc->base.metadata_size = 0;
   enc->base.destroy = vcn_enc_destroy;
   if (param->codec == AC_VIDEO_CODEC_AV1) {
      enc->base.av1_cdf_table_size = VCN_ENC_AV1_DEFAULT_CDF_SIZE;
      enc->base.init_av1_cdf_table_buf = vcn_enc_init_av1_cdf_table_buf;
      enc->base.query_av1_tile_config = vcn_enc_query_av1_tile_config;
   }
   enc->base.build_init_cmd = vcn_enc_build_init_cmd;
   enc->base.build_encode_cmd = vcn_enc_build_encode_cmd;
   enc->base.query_encode_cmd_scratch = vcn_enc_query_encode_cmd_scratch;

   return &enc->base;
}
