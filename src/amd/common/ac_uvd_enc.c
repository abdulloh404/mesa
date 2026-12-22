/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_uvd_enc.h"
#include "ac_video_bitstream.h"
#include "ac_cmdbuf.h"
#include "util/u_memory.h"

#define RENC_UVD_FW_INTERFACE_MAJOR_VERSION 1
#define RENC_UVD_FW_INTERFACE_MINOR_VERSION 1

#define RENC_UVD_IB_PARAM_SESSION_INFO               0x00000001
#define RENC_UVD_IB_PARAM_TASK_INFO                  0x00000002
#define RENC_UVD_IB_PARAM_SESSION_INIT               0x00000003
#define RENC_UVD_IB_PARAM_LAYER_CONTROL              0x00000004
#define RENC_UVD_IB_PARAM_LAYER_SELECT               0x00000005
#define RENC_UVD_IB_PARAM_SLICE_CONTROL              0x00000006
#define RENC_UVD_IB_PARAM_SPEC_MISC                  0x00000007
#define RENC_UVD_IB_PARAM_RATE_CONTROL_SESSION_INIT  0x00000008
#define RENC_UVD_IB_PARAM_RATE_CONTROL_LAYER_INIT    0x00000009
#define RENC_UVD_IB_PARAM_RATE_CONTROL_PER_PICTURE   0x0000000a
#define RENC_UVD_IB_PARAM_SLICE_HEADER               0x0000000b
#define RENC_UVD_IB_PARAM_ENCODE_PARAMS              0x0000000c
#define RENC_UVD_IB_PARAM_QUALITY_PARAMS             0x0000000d
#define RENC_UVD_IB_PARAM_DEBLOCKING_FILTER          0x0000000e
#define RENC_UVD_IB_PARAM_INTRA_REFRESH              0x0000000f
#define RENC_UVD_IB_PARAM_ENCODE_CONTEXT_BUFFER      0x00000010
#define RENC_UVD_IB_PARAM_VIDEO_BITSTREAM_BUFFER     0x00000011
#define RENC_UVD_IB_PARAM_FEEDBACK_BUFFER            0x00000012
#define RENC_UVD_IB_PARAM_INSERT_NALU_BUFFER         0x00000013
#define RENC_UVD_IB_PARAM_FEEDBACK_BUFFER_ADDITIONAL 0x00000014

#define RENC_UVD_IB_OP_INITIALIZE                0x08000001
#define RENC_UVD_IB_OP_CLOSE_SESSION             0x08000002
#define RENC_UVD_IB_OP_ENCODE                    0x08000003
#define RENC_UVD_IB_OP_INIT_RC                   0x08000004
#define RENC_UVD_IB_OP_INIT_RC_VBV_BUFFER_LEVEL  0x08000005
#define RENC_UVD_IB_OP_SET_SPEED_ENCODING_MODE   0x08000006
#define RENC_UVD_IB_OP_SET_BALANCE_ENCODING_MODE 0x08000007
#define RENC_UVD_IB_OP_SET_QUALITY_ENCODING_MODE 0x08000008

#define RENC_UVD_IF_MAJOR_VERSION_MASK  0xFFFF0000
#define RENC_UVD_IF_MAJOR_VERSION_SHIFT 16
#define RENC_UVD_IF_MINOR_VERSION_MASK  0x0000FFFF
#define RENC_UVD_IF_MINOR_VERSION_SHIFT 0

#define RENC_UVD_PREENCODE_MODE_NONE 0x00000000
#define RENC_UVD_PREENCODE_MODE_1X   0x00000001
#define RENC_UVD_PREENCODE_MODE_2X   0x00000002
#define RENC_UVD_PREENCODE_MODE_4X   0x00000004

#define RENC_UVD_SLICE_CONTROL_MODE_FIXED_CTBS 0x00000000
#define RENC_UVD_SLICE_CONTROL_MODE_FIXED_BITS 0x00000001

#define RENC_UVD_RATE_CONTROL_METHOD_NONE                    0x00000000
#define RENC_UVD_RATE_CONTROL_METHOD_LATENCY_CONSTRAINED_VBR 0x00000001
#define RENC_UVD_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR    0x00000002
#define RENC_UVD_RATE_CONTROL_METHOD_CBR                     0x00000003

#define RENC_UVD_NALU_TYPE_AUD             0x00000001
#define RENC_UVD_NALU_TYPE_VPS             0x00000002
#define RENC_UVD_NALU_TYPE_SPS             0x00000003
#define RENC_UVD_NALU_TYPE_PPS             0x00000004
#define RENC_UVD_NALU_TYPE_END_OF_SEQUENCE 0x00000005

#define RENC_UVD_SLICE_HEADER_TEMPLATE_MAX_TEMPLATE_SIZE_IN_DWORDS 16
#define RENC_UVD_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS        16

#define RENC_UVD_HEADER_INSTRUCTION_END                 0
#define RENC_UVD_HEADER_INSTRUCTION_DEPENDENT_SLICE_END 1
#define RENC_UVD_HEADER_INSTRUCTION_COPY                2
#define RENC_UVD_HEADER_INSTRUCTION_FIRST_SLICE         3
#define RENC_UVD_HEADER_INSTRUCTION_SLICE_SEGMENT       4
#define RENC_UVD_HEADER_INSTRUCTION_SLICE_QP_DELTA      5

#define RENC_UVD_PICTURE_TYPE_B      0
#define RENC_UVD_PICTURE_TYPE_P      1
#define RENC_UVD_PICTURE_TYPE_I      2
#define RENC_UVD_PICTURE_TYPE_P_SKIP 3

#define RENC_UVD_SWIZZLE_MODE_LINEAR               0
#define RENC_UVD_SWIZZLE_MODE_256B_D               2
#define RENC_UVD_SWIZZLE_MODE_4kB_D                6
#define RENC_UVD_SWIZZLE_MODE_64kB_D               10
#define RENC_UVD_INTRA_REFRESH_MODE_NONE           0
#define RENC_UVD_INTRA_REFRESH_MODE_CTB_MB_ROWS    1
#define RENC_UVD_INTRA_REFRESH_MODE_CTB_MB_COLUMNS 2

#define RENC_UVD_MAX_NUM_RECONSTRUCTED_PICTURES 34
#define RENC_UVD_ADDR_MODE_LINEAR               0
#define RENC_UVD_ADDR_MODE_PELE_8X8_1D          1
#define RENC_UVD_ADDR_MODE_32AS8_88             2

#define RENC_UVD_ARRAY_MODE_LINEAR         0
#define RENC_UVD_ARRAY_MODE_PELE_8X8_1D    2
#define RENC_UVD_ARRAY_MODE_2D_TILED_THIN1 4

#define RENC_UVD_VIDEO_BITSTREAM_BUFFER_MODE_LINEAR   0
#define RENC_UVD_VIDEO_BITSTREAM_BUFFER_MODE_CIRCULAR 1

#define RENC_UVD_FEEDBACK_BUFFER_MODE_LINEAR   0
#define RENC_UVD_FEEDBACK_BUFFER_MODE_CIRCULAR 1

#define RENC_UVD_FEEDBACK_STATUS_OK          0x00000000
#define RENC_UVD_FEEDBACK_STATUS_NOT_ENCODED 0x10000001

#define enc_cs(value) (cmd_buf->cs.buf[cmd_buf->cs.cdw++] = (value))

#define enc_begin(cmd) \
   { \
      uint32_t *begin = &cmd_buf->cs.buf[cmd_buf->cs.cdw++]; \
      enc_cs(cmd)

#define enc_end() \
   *begin = (&cmd_buf->cs.buf[cmd_buf->cs.cdw] - begin) * 4; \
   cmd_buf->total_task_size += *begin; \
   }

struct ac_uvd_encoder {
   struct ac_video_enc base;

   const struct radeon_info *info;
};

struct cmd_buffer {
   struct ac_uvd_encoder *enc;
   struct ac_cmdbuf cs;
   struct ac_video_bitstream bs;
   uint32_t aligned_width;
   uint32_t aligned_height;
   uint32_t padding_width;
   uint32_t padding_height;
   uint32_t *task_size;
   uint32_t total_task_size;
};

struct uvd_enc_dpb_sizes {
   uint32_t luma;
   uint32_t chroma;
   uint32_t pitch;
   uint32_t pre_luma;
   uint32_t pre_chroma;
   uint32_t pre_input;
   uint32_t pre_pitch;
};

static void
uvd_enc_query_dpb_sizes(struct ac_video_enc_session_param *param,
                        uint32_t width, uint32_t height, struct uvd_enc_dpb_sizes *sizes)
{
   uint32_t aligned_width = align(width, 64);
   uint32_t aligned_height = align(height, 64);
   uint32_t aligned_dpb_height = MAX2(256, aligned_height);

   memset(sizes, 0, sizeof(*sizes));

   sizes->pitch = align(aligned_width, 256);
   sizes->luma = align(sizes->pitch * aligned_dpb_height, 256);
   sizes->chroma = align(sizes->luma / 2, 256);

   if (param->preencode) {
      uint32_t pre_aligned_height = MAX2(align(aligned_height / 4, 256), 256);

      sizes->pre_pitch = align(aligned_width / 4, 256);
      sizes->pre_luma = align(sizes->pre_pitch * pre_aligned_height, 256);
      sizes->pre_chroma = align(sizes->pre_luma / 2, 256);
      sizes->pre_input = align(sizes->pitch * pre_aligned_height, 256);
   }
}

static void
uvd_enc_session_info(struct cmd_buffer *cmd_buf, uint64_t session_va)
{
   uint32_t interface_version =
      ((RENC_UVD_FW_INTERFACE_MAJOR_VERSION << RENC_UVD_IF_MAJOR_VERSION_SHIFT) |
       (RENC_UVD_FW_INTERFACE_MINOR_VERSION << RENC_UVD_IF_MINOR_VERSION_SHIFT));

   enc_begin(RENC_UVD_IB_PARAM_SESSION_INFO);
   enc_cs(0);
   enc_cs(interface_version);
   enc_cs(session_va >> 32);
   enc_cs(session_va);
   enc_end();
}

static void
uvd_enc_task_info(struct cmd_buffer *cmd_buf, uint32_t task_id, uint64_t feedback_va)
{
   cmd_buf->total_task_size = 0;

   enc_begin(RENC_UVD_IB_PARAM_TASK_INFO);
   cmd_buf->task_size = &cmd_buf->cs.buf[cmd_buf->cs.cdw++];
   enc_cs(task_id);
   enc_cs(feedback_va ? 1 : 0);
   enc_end();
}

static void
uvd_enc_op_init(struct cmd_buffer *cmd_buf)
{
   enc_begin(RENC_UVD_IB_OP_INITIALIZE);
   enc_end();
}

static void
uvd_enc_session_init(struct cmd_buffer *cmd_buf, bool preencode)
{
   enc_begin(RENC_UVD_IB_PARAM_SESSION_INIT);
   enc_cs(cmd_buf->aligned_width);
   enc_cs(cmd_buf->aligned_height);
   enc_cs(cmd_buf->padding_width);
   enc_cs(cmd_buf->padding_height);
   enc_cs(preencode ? RENC_UVD_PREENCODE_MODE_4X : RENC_UVD_PREENCODE_MODE_NONE);
   enc_cs(preencode ? 1 : 0);
   enc_end();
}

static void
uvd_enc_quality_params(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_session_param *param)
{
   uint32_t vbaq_mode = 0;

   if (param && param->vbaq_mode != MMLIB_ENC_VBAQ_MODE_NONE)
      vbaq_mode = 1;

   /* Enable cu_qp_delta */
   if (!param || param->rate_control_method == MMLIB_ENC_RATE_CONTROL_METHOD_NONE)
      vbaq_mode = 1;

   enc_begin(RENC_UVD_IB_PARAM_QUALITY_PARAMS);
   enc_cs(vbaq_mode);
   enc_cs(0); /* scene_change_sensitivity */
   enc_cs(0); /* scene_change_min_idr_interval */
   enc_end();
}

static void
uvd_enc_rc_session_init(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_session_param *param)
{
   uint32_t rc_method;

   switch (param->rate_control_method) {
   case MMLIB_ENC_RATE_CONTROL_METHOD_LATENCY_CONSTRAINED_VBR:
      rc_method = RENC_UVD_RATE_CONTROL_METHOD_LATENCY_CONSTRAINED_VBR;
      break;
   case MMLIB_ENC_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR:
      rc_method = RENC_UVD_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR;
      break;
   case MMLIB_ENC_RATE_CONTROL_METHOD_CBR:
      rc_method = RENC_UVD_RATE_CONTROL_METHOD_CBR;
      break;
   default:
      rc_method = RENC_UVD_RATE_CONTROL_METHOD_NONE;
      break;
   }

   enc_begin(RENC_UVD_IB_PARAM_RATE_CONTROL_SESSION_INIT);
   enc_cs(rc_method);
   enc_cs(param->initial_buffer_fullness);
   enc_end();
}

static void
uvd_enc_layer_control(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_config *param)
{
   enc_begin(RENC_UVD_IB_PARAM_LAYER_CONTROL);
   enc_cs(cmd_buf->enc->base.param.max_num_temporal_layers);
   enc_cs(param->num_temporal_layers);
   enc_end();
}

static void
uvd_enc_layer_select(struct cmd_buffer *cmd_buf, uint32_t index)
{
   enc_begin(RENC_UVD_IB_PARAM_LAYER_SELECT);
   enc_cs(index);
   enc_end();
}

static uint32_t
uvd_per_frame_integer(uint32_t bitrate, uint32_t den, uint32_t num)
{
   uint64_t rate_den = (uint64_t)bitrate * (uint64_t)den;
   return (uint32_t)(rate_den / num);
}

static uint32_t
uvd_per_frame_frac(uint32_t bitrate, uint32_t den, uint32_t num)
{
   uint64_t rate_den = (uint64_t)bitrate * (uint64_t)den;
   uint64_t remainder = rate_den % num;
   return (uint32_t)((remainder << 32) / num);
}

static void
uvd_enc_rc_layer_init(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_layer_param *param)
{
   uint32_t frame_rate_num = param->frame_rate_numerator;
   uint32_t frame_rate_den = param->frame_rate_denominator;

   enc_begin(RENC_UVD_IB_PARAM_RATE_CONTROL_LAYER_INIT);
   enc_cs(param->target_bit_rate);
   enc_cs(param->peak_bit_rate);
   enc_cs(frame_rate_num);
   enc_cs(frame_rate_den);
   enc_cs(param->vbv_buffer_size);
   enc_cs(uvd_per_frame_integer(param->target_bit_rate, frame_rate_den, frame_rate_num));
   enc_cs(uvd_per_frame_integer(param->peak_bit_rate, frame_rate_den, frame_rate_num));
   enc_cs(uvd_per_frame_frac(param->peak_bit_rate, frame_rate_den, frame_rate_num));
   enc_end();
}

static void
uvd_enc_rc_per_pic(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_picture_param *param)
{
   enc_begin(RENC_UVD_IB_PARAM_RATE_CONTROL_PER_PICTURE);
   enc_cs(param->qp_i);
   enc_cs(param->min_qp_i);
   enc_cs(param->max_qp_i);
   enc_cs(param->max_au_size_i);
   enc_cs(param->enable_filler_data ? 1 : 0);
   enc_cs(param->skip_frame_enable ? 1 : 0);
   enc_cs(param->enforce_hrd ? 1 : 0);
   enc_end();
}

static void
uvd_enc_slice_control(struct cmd_buffer *cmd_buf, mmlib_enc_hevc_encode_param *param)
{
   enc_begin(RENC_UVD_IB_PARAM_SLICE_CONTROL);
   enc_cs(RENC_UVD_SLICE_CONTROL_MODE_FIXED_CTBS);
   enc_cs(param->slice_size);
   enc_cs(param->slice_size);
   enc_end();
}

static void
uvd_enc_spec_misc(struct cmd_buffer *cmd_buf, mmlib_enc_hevc_build_encode_command_input *param)
{
   enc_begin(RENC_UVD_IB_PARAM_SPEC_MISC);
   enc_cs(param->p_sps_param->log2_min_luma_coding_block_size_minus3);
   enc_cs(param->p_sps_param->amp_enabled_flag ? 0 : 1);
   enc_cs(param->p_sps_param->strong_intra_smoothing_enabled_flag ? 1 : 0);
   enc_cs(param->p_pps_param->constrained_intra_pred_flag ? 1 : 0);
   enc_cs(param->p_slice_header_param->cabac_init_flag ? 1 : 0);
   enc_cs(1); /* half_pel_enabled */
   enc_cs(1); /* quarter_pel_enabled */
   enc_end();
}

static void
uvd_enc_deblocking_filter(struct cmd_buffer *cmd_buf, mmlib_enc_hevc_build_encode_command_input *param)
{
   enc_begin(RENC_UVD_IB_PARAM_DEBLOCKING_FILTER);
   enc_cs(param->p_slice_header_param->loop_filter_across_slices_enabled ? 1 : 0);
   enc_cs(param->p_slice_header_param->deblocking_filter_disabled ? 1 : 0);
   enc_cs(param->p_slice_header_param->beta_offset_div2);
   enc_cs(param->p_slice_header_param->tc_offset_div2);
   enc_cs(param->p_pps_param->pps_cb_qp_offset);
   enc_cs(param->p_pps_param->pps_cr_qp_offset);
   enc_end();
}

static void
uvd_enc_header_copy(struct cmd_buffer *cmd_buf, uint32_t *instruction, uint32_t *num_bits,
                    uint32_t *inst_index, uint32_t *bits_copied)
{
   ac_video_bs_flush_headers(&cmd_buf->bs);

   if (cmd_buf->bs.bits_output == *bits_copied)
      return;

   instruction[*inst_index] = RENC_UVD_HEADER_INSTRUCTION_COPY;
   num_bits[*inst_index] = cmd_buf->bs.bits_output - *bits_copied;
   *bits_copied = cmd_buf->bs.bits_output;
   (*inst_index)++;
}

static bool
uvd_enc_slice_header(struct cmd_buffer *cmd_buf, mmlib_enc_hevc_build_encode_command_input *param)
{
   uint32_t inst_index = 0;
   uint32_t bits_copied = 0;
   uint32_t num_pic_total_curr = 0;
   uint32_t instruction[RENC_UVD_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS] = {0};
   uint32_t num_bits[RENC_UVD_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS] = {0};
   mmlib_enc_hevc_sps_param *sps = param->p_sps_param;
   mmlib_enc_hevc_pps_param *pps = param->p_pps_param;
   mmlib_enc_hevc_slice_header_param *slice = param->p_slice_header_param;
   mmlib_enc_hevc_encode_param *enc = param->p_encode_param;

   enc_begin(RENC_UVD_IB_PARAM_SLICE_HEADER);
   ac_video_bs_reset(&cmd_buf->bs, NULL, &cmd_buf->cs);
   ac_video_bs_set_emulation_prevention(&cmd_buf->bs, false);

   uint32_t cdw_start = cmd_buf->cs.cdw;

   ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0x0, 1);
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->nal_type, 6);
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, 0x0, 6);
   ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->temporal_id + 1, 3);

   uvd_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);
   instruction[inst_index++] = RENC_UVD_HEADER_INSTRUCTION_FIRST_SLICE;

   if (slice->nal_type >= 16 && slice->nal_type <= 23)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->no_output_of_prior_pics_flag, 1);

   ac_video_bs_code_ue(&cmd_buf->bs, slice->slice_pic_parameter_set_id);

   uvd_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);
   instruction[inst_index++] = RENC_UVD_HEADER_INSTRUCTION_SLICE_SEGMENT;
   instruction[inst_index++] = RENC_UVD_HEADER_INSTRUCTION_DEPENDENT_SLICE_END;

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

            mmlib_enc_hevc_short_term_ref_pic_set *ref_rps;
            uint32_t ref_rps_idx = sps->num_short_term_ref_pic_sets - (rps->delta_idx_minus1 + 1);
            if (ref_rps_idx == sps->num_short_term_ref_pic_sets)
               ref_rps = rps;
            else
               ref_rps = &sps->short_term_ref_pic_set[ref_rps_idx];

            for (uint32_t i = 0; i <= (ref_rps->num_negative_pics + ref_rps->num_positive_pics); i++) {
               ac_video_bs_code_fixed_bits(&cmd_buf->bs, rps->used_by_curr_pic_flag[i], 1);
               if (!rps->used_by_curr_pic_flag[i])
                  ac_video_bs_code_fixed_bits(&cmd_buf->bs, rps->use_delta_flag[i], 1);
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
      } else if (sps->num_short_term_ref_pic_sets > 1) {
         ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->short_term_ref_pic_set_idx,
                                     util_logbase2_ceil(sps->num_short_term_ref_pic_sets));
      }

      if (sps->long_term_ref_pics_present_flag) {
         if (sps->num_long_term_ref_pics_sps > 0)
            ac_video_bs_code_ue(&cmd_buf->bs, slice->num_long_term_sps);
         ac_video_bs_code_ue(&cmd_buf->bs, slice->num_long_term_pics);
         for (uint32_t i = 0; i < slice->num_long_term_sps + slice->num_long_term_pics; i++) {
            if (i < slice->num_long_term_sps) {
               if (sps->num_long_term_ref_pics_sps > 1)
                  ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->lt_idx_sps[i],
                                              util_logbase2_ceil(sps->num_long_term_ref_pics_sps));
            } else {
               ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->poc_lsb_lt[i],
                                           sps->log2_max_pic_order_cnt_lsb_minus4 + 4);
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

   uvd_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);
   instruction[inst_index++] = RENC_UVD_HEADER_INSTRUCTION_SLICE_QP_DELTA;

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

   if (pps->pps_loop_filter_across_slices_enabled_flag && !slice->deblocking_filter_disabled)
      ac_video_bs_code_fixed_bits(&cmd_buf->bs, slice->loop_filter_across_slices_enabled, 1);

   uvd_enc_header_copy(cmd_buf, instruction, num_bits, &inst_index, &bits_copied);
   instruction[inst_index] = RENC_UVD_HEADER_INSTRUCTION_END;

   uint32_t cdw_filled = cmd_buf->cs.cdw - cdw_start;
   if (cdw_filled > RENC_UVD_SLICE_HEADER_TEMPLATE_MAX_TEMPLATE_SIZE_IN_DWORDS)
      return false;
   for (uint32_t i = 0; i < RENC_UVD_SLICE_HEADER_TEMPLATE_MAX_TEMPLATE_SIZE_IN_DWORDS - cdw_filled; i++)
      enc_cs(0);
   for (uint32_t i = 0; i < RENC_UVD_SLICE_HEADER_TEMPLATE_MAX_NUM_INSTRUCTIONS; i++) {
      enc_cs(instruction[i]);
      enc_cs(num_bits[i]);
   }
   enc_end();
   return true;
}

static void
uvd_enc_params(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   uint32_t pic_type;
   uint32_t ref0_idx = 0xffffffff;

   switch (cmd->codec_param.hevc.p_encode_param->picture_type) {
   case MMLIB_ENC_HEVC_PICTURE_TYPE_IDR:
   case MMLIB_ENC_HEVC_PICTURE_TYPE_I:
      pic_type = RENC_UVD_PICTURE_TYPE_I;
      break;
   case MMLIB_ENC_HEVC_PICTURE_TYPE_P:
      pic_type = RENC_UVD_PICTURE_TYPE_P;
      break;
   case MMLIB_ENC_HEVC_PICTURE_TYPE_PSKIP:
      pic_type = RENC_UVD_PICTURE_TYPE_P_SKIP;
      break;
   case MMLIB_ENC_HEVC_PICTURE_TYPE_B:
      pic_type = RENC_UVD_PICTURE_TYPE_B;
      break;
   default:
      UNREACHABLE("invalid pic type");
   }

   if (cmd->codec_param.hevc.p_encode_param->num_list0_reference_pictures > 0)
      ref0_idx = cmd->codec_param.hevc.p_encode_param->pp_list0_reference_pictures[0]->reference_picture_index;

   enc_begin(RENC_UVD_IB_PARAM_ENCODE_PARAMS);
   enc_cs(pic_type);
   enc_cs(cmd->bitstream_size);
   enc_cs(cmd->encode_surface.planes[0].va >> 32);
   enc_cs(cmd->encode_surface.planes[0].va);
   enc_cs(cmd->encode_surface.planes[1].va >> 32);
   enc_cs(cmd->encode_surface.planes[1].va);
   if (cmd_buf->enc->info->gfx_level >= GFX9) {
      enc_cs(cmd->encode_surface.planes[0].surf->u.gfx9.surf_pitch * cmd->encode_surface.planes[0].surf->bpe);
      enc_cs(cmd->encode_surface.planes[1].surf->u.gfx9.surf_pitch * cmd->encode_surface.planes[1].surf->bpe);
      enc_cs(0);
      enc_cs(cmd->encode_surface.planes[0].surf->u.gfx9.swizzle_mode);
   } else {
      enc_cs(cmd->encode_surface.planes[0].surf->u.legacy.level[0].nblk_x * cmd->encode_surface.planes[0].surf->bpe);
      enc_cs(cmd->encode_surface.planes[1].surf->u.legacy.level[0].nblk_x * cmd->encode_surface.planes[1].surf->bpe);
      enc_cs(0); /* addr_mode */
      enc_cs(0); /* array_mode */
   }
   enc_cs(ref0_idx);
   enc_cs(cmd->codec_param.hevc.p_encode_param->reconstructed_picture_index);
   enc_end();
}

static void
uvd_enc_context(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   uint32_t offset = 0;
   struct uvd_enc_dpb_sizes sizes;

   uvd_enc_query_dpb_sizes(&cmd_buf->enc->base.param, cmd->dpb_width, cmd->dpb_height, &sizes);

   enc_begin(RENC_UVD_IB_PARAM_ENCODE_CONTEXT_BUFFER);
   enc_cs(cmd->context_va >> 32);
   enc_cs(cmd->context_va);
   enc_cs(0); /* ref_pic_addr_mode */
   enc_cs(cmd_buf->enc->base.param.preencode || cmd_buf->enc->info->gfx_level < GFX9 ? 0 : RENC_UVD_SWIZZLE_MODE_256B_D);
   enc_cs(sizes.pitch);
   enc_cs(sizes.pitch);
   enc_cs(cmd->num_refs);
   for (uint32_t i = 0; i < RENC_UVD_MAX_NUM_RECONSTRUCTED_PICTURES; i++) {
      if (i < cmd->num_refs) {
         enc_cs(offset);
         offset += sizes.luma;
         enc_cs(offset);
         offset += sizes.chroma;
      } else {
         enc_cs(0);
         enc_cs(0);
      }
   }
   enc_cs(sizes.pre_pitch);
   enc_cs(sizes.pre_pitch);
   for (uint32_t i = 0; i < RENC_UVD_MAX_NUM_RECONSTRUCTED_PICTURES; i++) {
      if (i < cmd->num_refs) {
         enc_cs(offset);
         offset += sizes.pre_luma;
         enc_cs(offset);
         offset += sizes.pre_chroma;
      } else {
         enc_cs(0);
         enc_cs(0);
      }
   }
   enc_cs(sizes.pre_input ? offset : 0);
   offset += sizes.pre_input;
   enc_cs(sizes.pre_input ? offset : 0);
   offset += sizes.pre_input;
   enc_end();
}

static void
uvd_enc_bitstream(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   enc_begin(RENC_UVD_IB_PARAM_VIDEO_BITSTREAM_BUFFER);
   enc_cs(RENC_UVD_SWIZZLE_MODE_LINEAR);
   enc_cs(cmd->bitstream_va >> 32);
   enc_cs(cmd->bitstream_va);
   enc_cs(cmd->bitstream_size);
   enc_cs(0); /* video_bitstream_data_offset */
   enc_end();
}

static void
uvd_enc_feedback(struct cmd_buffer *cmd_buf, uint64_t feedback_va)
{
   enc_begin(RENC_UVD_IB_PARAM_FEEDBACK_BUFFER);
   enc_cs(RENC_UVD_FEEDBACK_BUFFER_MODE_LINEAR);
   enc_cs(feedback_va >> 32);
   enc_cs(feedback_va);
   enc_cs(1); /* feedback_buffer_size */
   enc_cs(64); /* feedback_buffer_data_size */
   enc_end();
}

static void
uvd_enc_intra_refresh(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   enc_begin(RENC_UVD_IB_PARAM_INTRA_REFRESH);
   enc_cs(cmd->codec_param.hevc.p_encode_param->intra_refresh_mode);
   enc_cs(cmd->codec_param.hevc.p_encode_param->intra_refresh_offset);
   enc_cs(cmd->codec_param.hevc.p_encode_param->intra_refresh_size);
   enc_end();
}

static void
uvd_enc_op_preset(struct cmd_buffer *cmd_buf, mmlib_enc_speed_quality_preset preset)
{
   uint32_t cmd;

   switch (preset) {
   case MMLIB_ENC_SPEED_QUALITY_PRESET_SPEED:
      cmd = RENC_UVD_IB_OP_SET_SPEED_ENCODING_MODE;
      break;
   case MMLIB_ENC_SPEED_QUALITY_PRESET_QUALITY:
   case MMLIB_ENC_SPEED_QUALITY_PRESET_HIGH_QUALITY:
      cmd = RENC_UVD_IB_OP_SET_QUALITY_ENCODING_MODE;
      break;
   case MMLIB_ENC_SPEED_QUALITY_PRESET_BALANCED:
   default:
      cmd = RENC_UVD_IB_OP_SET_BALANCE_ENCODING_MODE;
      break;
   };

   enc_begin(cmd);
   enc_end();
}

static void
uvd_enc_op_encode(struct cmd_buffer *cmd_buf)
{
   enc_begin(RENC_UVD_IB_OP_ENCODE);
   enc_end();
}

static int
uvd_enc_build_init_cmd(struct ac_video_enc *encoder, struct ac_video_enc_init_cmd *cmd)
{
   struct ac_uvd_encoder *enc = (struct ac_uvd_encoder *)encoder;

   struct cmd_buffer cmd_buf = {
      .enc = enc,
      .cs = {
         .max_dw = encoder->max_cmd_dw,
         .buf = cmd->cmd_buffer,
      },
      .aligned_width = cmd->aligned_width,
      .aligned_height = cmd->aligned_height,
   };

   if (!cmd->ib_offset)
      uvd_enc_session_info(&cmd_buf, cmd->session_va);
   uvd_enc_task_info(&cmd_buf, 0, 0);

   if (cmd->initialize) {
      uvd_enc_op_init(&cmd_buf);
      uvd_enc_session_init(&cmd_buf, encoder->param.preencode);
   }

   if (cmd->config) {
      uvd_enc_quality_params(&cmd_buf, cmd->config->p_session_param);
      uvd_enc_rc_session_init(&cmd_buf, cmd->config->p_session_param);
      uvd_enc_layer_control(&cmd_buf, cmd->config);
      for (uint32_t i = 0; i < cmd->config->num_layer_configurations; i++) {
         uvd_enc_layer_select(&cmd_buf, i);
         uvd_enc_rc_layer_init(&cmd_buf, cmd->config->pp_layer_param[i]);
      }
      for (uint32_t i = 0; i < cmd->config->num_picture_configurations; i++) {
         uvd_enc_layer_select(&cmd_buf, i);
         uvd_enc_rc_per_pic(&cmd_buf, cmd->config->pp_picture_param[i]);
      }
   }

   *cmd_buf.task_size = cmd_buf.total_task_size;
   cmd->out.cmd_dw = cmd_buf.cs.cdw;
   return 0;
}

static int
uvd_enc_build_encode_cmd(struct ac_video_enc *encoder, struct ac_video_enc_encode_cmd *cmd)
{
   struct ac_uvd_encoder *enc = (struct ac_uvd_encoder *)encoder;
   mmlib_enc_hevc_encode_param *param = cmd->codec_param.hevc.p_encode_param;

   struct cmd_buffer cmd_buf = {
      .enc = enc,
      .cs = {
         .max_dw = encoder->max_cmd_dw,
         .buf = cmd->cmd_buffer,
      },
      .aligned_width = param->pic_width_in_luma_samples,
      .aligned_height = param->pic_height_in_luma_samples,
      .padding_width = cmd->padding_width,
      .padding_height = cmd->padding_height,
   };

   if (!cmd->ib_offset)
      uvd_enc_session_info(&cmd_buf, cmd->session_va);
   uvd_enc_task_info(&cmd_buf, param->task_id, cmd->feedback_va);
   if (param->initialize)
      uvd_enc_op_init(&cmd_buf);
   uvd_enc_session_init(&cmd_buf, encoder->param.preencode);

   if (param->p_rate_quality_control_config) {
      if (param->p_rate_quality_control_config->p_session_param) {
         uvd_enc_quality_params(&cmd_buf, param->p_rate_quality_control_config->p_session_param);
         uvd_enc_rc_session_init(&cmd_buf, param->p_rate_quality_control_config->p_session_param);
      }
      uvd_enc_layer_control(&cmd_buf, param->p_rate_quality_control_config);
      for (uint32_t i = 0; i < param->p_rate_quality_control_config->num_layer_configurations; i++) {
         uvd_enc_layer_select(&cmd_buf, i);
         uvd_enc_rc_layer_init(&cmd_buf, param->p_rate_quality_control_config->pp_layer_param[i]);
      }
      for (uint32_t i = 0; i < param->p_rate_quality_control_config->num_picture_configurations; i++) {
         uvd_enc_layer_select(&cmd_buf, i);
         uvd_enc_rc_per_pic(&cmd_buf, param->p_rate_quality_control_config->pp_picture_param[i]);
      }
   }

   if (cmd->rc_method == MMLIB_ENC_RATE_CONTROL_METHOD_NONE)
      uvd_enc_quality_params(&cmd_buf, NULL);

   uvd_enc_slice_control(&cmd_buf, param);
   uvd_enc_spec_misc(&cmd_buf, &cmd->codec_param.hevc);
   uvd_enc_deblocking_filter(&cmd_buf, &cmd->codec_param.hevc);
   if (!uvd_enc_slice_header(&cmd_buf, &cmd->codec_param.hevc))
      return 1;

   uvd_enc_layer_select(&cmd_buf, cmd->codec_param.hevc.p_slice_header_param->temporal_id);
   uvd_enc_params(&cmd_buf, cmd);
   uvd_enc_context(&cmd_buf, cmd);
   uvd_enc_bitstream(&cmd_buf, cmd);
   uvd_enc_feedback(&cmd_buf, cmd->feedback_va);
   uvd_enc_intra_refresh(&cmd_buf, cmd);

   uvd_enc_op_preset(&cmd_buf, param->speed_quality_preset);
   uvd_enc_op_encode(&cmd_buf);

   *cmd_buf.task_size = cmd_buf.total_task_size;
   cmd->out.cmd_dw = cmd_buf.cs.cdw;
   return 0;
}

static void
uvd_enc_destroy(struct ac_video_enc *encoder)
{
   FREE(encoder);
}

uint32_t
ac_uvd_enc_dpb_size(const struct radeon_info *info, struct ac_video_enc_session_param *param)
{
   uint32_t size = 0;
   struct uvd_enc_dpb_sizes sizes;

   uvd_enc_query_dpb_sizes(param, param->max_width, param->max_height, &sizes);

   size += sizes.luma * param->max_num_ref;
   size += sizes.chroma * param->max_num_ref;

   if (param->preencode) {
      size += sizes.pre_input * 2;
      size += sizes.pre_luma * param->max_num_ref;
      size += sizes.pre_chroma * param->max_num_ref;
   }

   return size;
}

void
ac_uvd_enc_read_feedback(const struct radeon_info *info, struct ac_video_enc_feedback *feedback)
{
   uint32_t *fb = feedback->feedback_ptr;
   feedback->out.task_id = fb[0];
   feedback->out.status = fb[3];
   feedback->out.bitstream_size = fb[6] - fb[9];
}

struct ac_video_enc *
ac_uvd_create_video_encoder(const struct radeon_info *info, struct ac_video_enc_session_param *param)
{
   struct ac_uvd_encoder *enc = CALLOC_STRUCT(ac_uvd_encoder);
   if (!enc)
      return NULL;

   enc->info = info;

   enc->base.ip_type = AMD_IP_UVD_ENC;
   enc->base.param = *param;
   enc->base.max_cmd_dw = 512;
   enc->base.destroy = uvd_enc_destroy;
   enc->base.build_init_cmd = uvd_enc_build_init_cmd;
   enc->base.build_encode_cmd = uvd_enc_build_encode_cmd;

   return &enc->base;
}
