/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_vce_enc.h"
#include "ac_cmdbuf.h"
#include "ac_uvd_dec.h"
#include "util/u_memory.h"

#define RVCE_ENC_COMMAND_SESSION                         0x00000001
#define RVCE_ENC_COMMAND_TASK_INFO                       0x00000002
#define RVCE_ENC_COMMAND_CREATE                          0x01000001
#define RVCE_ENC_COMMAND_DESTROY                         0x02000001
#define RVCE_ENC_COMMAND_ENCODE                          0x03000001
#define RVCE_ENC_COMMAND_CONFIG_EXTENSION                0x04000001
#define RVCE_ENC_COMMAND_CONFIG_PIC_CONTROL              0x04000002
#define RVCE_ENC_COMMAND_CONFIG_RATE_CONTROL             0x04000005
#define RVCE_ENC_COMMAND_CONFIG_MOTION_ESTIMATION        0x04000007
#define RVCE_ENC_COMMAND_CONFIG_RDO                      0x04000008
#define RVCE_ENC_COMMAND_SEI_MESSAGE                     0x0400000d
#define RVCE_ENC_COMMAND_ENCODE_CONTEXT_BUFFER           0x05000001
#define RVCE_ENC_COMMAND_AUXILIARY_BUFFER                0x05000002
#define RVCE_ENC_COMMAND_VIDEO_BITSTREAM_BUFFER          0x05000004
#define RVCE_ENC_COMMAND_FEEDBACK_BUFFER                 0x05000005

#define RVCE_TASK_OPERATION_CREATE_SESSION               0
#define RVCE_TASK_OPERATION_DESTROY_SESSION              1
#define RVCE_TASK_OPERATION_CONFIG                       2
#define RVCE_TASK_OPERATION_ENCODE                       3

#define RVCE_MAX_BITSTREAM_OUTPUT_ROW_SIZE               (4096 * 16 * 2.5)
#define RVCE_MAX_AUX_BUFFER_NUM                          4

#define enc_cs(value) (cmd_buf->cs.buf[cmd_buf->cs.cdw++] = (value))

#define enc_begin(cmd) \
   { \
      uint32_t *begin = &cmd_buf->cs.buf[cmd_buf->cs.cdw++]; \
      enc_cs(cmd)

#define enc_end() \
   *begin = (&cmd_buf->cs.buf[cmd_buf->cs.cdw] - begin) * 4; \
   cmd_buf->total_ib_size += *begin / 4; \
   }

struct ac_vce_encoder {
   struct ac_video_enc base;

   const struct radeon_info *info;
   uint32_t fw_version;
   uint32_t stream_handle;
   bool dual_pipe;
   uint32_t picture_count;
};

struct cmd_buffer {
   struct ac_vce_encoder *enc;
   struct ac_cmdbuf cs;
   uint32_t aligned_width;
   uint32_t aligned_height;
   uint32_t *task_offset;
   uint32_t total_ib_size;
};

struct vce_enc_dpb_sizes {
   uint32_t luma;
   uint32_t chroma;
   uint32_t pitch;
   uint32_t height;
};

static uint32_t
pic_type(mmlib_enc_avc_picture_type type)
{
   switch (type) {
   case MMLIB_ENC_AVC_PICTURE_TYPE_IDR:
      return 3;
   case MMLIB_ENC_AVC_PICTURE_TYPE_I:
      return 2;
   case MMLIB_ENC_AVC_PICTURE_TYPE_P:
      return 0;
   case MMLIB_ENC_AVC_PICTURE_TYPE_PSKIP:
      return 4;
   case MMLIB_ENC_AVC_PICTURE_TYPE_B:
      return 1;
   default:
      UNREACHABLE("invalid pic type");
   }
}

static void
vce_enc_query_dpb_sizes(uint32_t width, uint32_t height, struct vce_enc_dpb_sizes *sizes)
{
   memset(sizes, 0, sizeof(*sizes));

   sizes->pitch = align(width, 256);
   sizes->height = align(height, 16);
   sizes->luma = align(sizes->pitch * sizes->height, 256);
   sizes->chroma = align(sizes->luma / 2, 256);
}

static void
vce_enc_session(struct cmd_buffer *cmd_buf)
{
   enc_begin(RVCE_ENC_COMMAND_SESSION);
   enc_cs(cmd_buf->enc->stream_handle);
   enc_end();
}

static void
vce_enc_task_info(struct cmd_buffer *cmd_buf, uint32_t op, uint32_t fb_idx)
{
   enc_begin(RVCE_ENC_COMMAND_TASK_INFO);
   cmd_buf->task_offset = &cmd_buf->cs.buf[cmd_buf->cs.cdw++];
   enc_cs(op);
   enc_cs(0); /* ref_pic_dependency */
   enc_cs(0); /* colloc_flag_dependency */
   enc_cs(fb_idx);
   enc_cs(0); /* video_bitstream_ring_index */
   enc_end();
}

static void
vce_enc_create(struct cmd_buffer *cmd_buf, uint32_t profile, uint32_t level)
{
   struct vce_enc_dpb_sizes sizes;

   vce_enc_query_dpb_sizes(cmd_buf->aligned_width, cmd_buf->aligned_height, &sizes);

   enc_begin(RVCE_ENC_COMMAND_CREATE);
   enc_cs(0); /* use_circular_buffer */
   enc_cs(profile);
   enc_cs(level);
   enc_cs(0); /* pic_struct_restriction */
   enc_cs(cmd_buf->aligned_width);
   enc_cs(cmd_buf->aligned_height);
   enc_cs(sizes.pitch);
   enc_cs(sizes.pitch);
   enc_cs(sizes.height / 8);
   if (cmd_buf->enc->fw_version >= 52) {
      enc_cs(0x01000201);
      enc_cs(0); /* pre_encode_context_buffer_offset */
      enc_cs(0); /* pre_encode_input_luma_buffer_offset */
      enc_cs(0); /* pre_encode_input_chroma_buffer_offset */
      enc_cs(0); /* pre_encode_mode, pre_encode_chroma, vbaq, scene_change_sensitivity */
   } else {
      enc_cs(0);
   }
   enc_end();
}

static void
vce_enc_destroy(struct cmd_buffer *cmd_buf)
{
   enc_begin(RVCE_ENC_COMMAND_DESTROY);
   enc_end();
}

static void
vce_enc_config_extension(struct cmd_buffer *cmd_buf)
{
   enc_begin(RVCE_ENC_COMMAND_CONFIG_EXTENSION);
   enc_cs(0); /* enable_perf_logging */
   enc_end();
}

static void
vce_enc_rate_control(struct cmd_buffer *cmd_buf, mmlib_enc_rate_quality_control_config *rc,
                     uint32_t gop_size)
{
   uint32_t rc_method = 0;
   uint32_t target_bit_rate = rc->pp_layer_param[0]->target_bit_rate;
   uint32_t peak_bit_rate = rc->pp_layer_param[0]->peak_bit_rate;
   uint32_t frame_rate_num = rc->pp_layer_param[0]->frame_rate_numerator;
   uint32_t frame_rate_den = rc->pp_layer_param[0]->frame_rate_denominator;

   switch (rc->p_session_param->rate_control_method) {
   case MMLIB_ENC_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR:
      rc_method = 4;
      break;
   case MMLIB_ENC_RATE_CONTROL_METHOD_CBR:
      rc_method = 3;
      break;
   default:
      break;
   }

   enc_begin(RVCE_ENC_COMMAND_CONFIG_RATE_CONTROL);
   enc_cs(rc_method);
   enc_cs(target_bit_rate);
   enc_cs(peak_bit_rate);
   enc_cs(frame_rate_num);
   enc_cs(gop_size);
   enc_cs(rc->pp_picture_param[0]->qp_i);
   enc_cs(rc->pp_picture_param[0]->qp_p);
   enc_cs(rc->pp_picture_param[0]->qp_b);
   enc_cs(rc->pp_layer_param[0]->vbv_buffer_size);
   enc_cs(frame_rate_den);
   enc_cs(rc->p_session_param->initial_buffer_fullness);
   enc_cs(rc->pp_picture_param[0]->max_au_size_i);
   enc_cs(0); /* qp_initial_mode */
   enc_cs(target_bit_rate * ((float)frame_rate_den / frame_rate_num));
   enc_cs(peak_bit_rate * ((float)frame_rate_den / frame_rate_num));
   enc_cs((((peak_bit_rate * (uint64_t)frame_rate_den) % frame_rate_num) << 32) / frame_rate_num);
   enc_cs(rc->pp_picture_param[0]->min_qp_i);
   enc_cs(rc->pp_picture_param[0]->max_qp_i);
   enc_cs(rc->pp_picture_param[0]->skip_frame_enable ? 1 : 0);
   enc_cs(rc->pp_picture_param[0]->enable_filler_data ? 1 : 0);
   enc_cs(rc->pp_picture_param[0]->enforce_hrd ? 1 : 0);
   enc_cs(0); /* b_pics_delta_qp */
   enc_cs(0); /* ref_b_pics_delta_qp */
   enc_cs(0); /* rc_reinit_disable */
   if (cmd_buf->enc->fw_version >= 50) {
      enc_cs(0); /* lcvbr_init_qp_flag */
      enc_cs(0); /* lcvbrsatd_based_nonlinear_bit_budget_flag */
   }
   enc_end();
}

static void
vce_enc_motion_estimation(struct cmd_buffer *cmd_buf, mmlib_enc_speed_quality_preset preset)
{
   uint32_t ime_decimation_search = 1;
   uint32_t motion_est_half_pixel = 1;
   uint32_t motion_est_quarter_pixel = 1;
   uint32_t disable_favor_pmv_point = 0;
   uint32_t lsmvert = 2;
   uint32_t disable_16x16_frame1 = 0;
   uint32_t disable_satd = 0;
   uint32_t ime_skip_x = 0;
   uint32_t ime_skip_y = 0;
   uint32_t ime2_search_range_x = 4;
   uint32_t ime2_search_range_y = 4;
   uint32_t parallel_mode_speedup_enable = 0;
   uint32_t fme0_enc_disable_sub_mode = 0;
   uint32_t fme1_enc_disable_sub_mode = 0;
   uint32_t ime_sw_speedup_enable = 0;
   uint32_t force_zero_point_center;
   uint32_t search_range_x;
   uint32_t search_range_y;
   uint32_t search1_range_x;
   uint32_t search1_range_y;
   uint32_t enable_amd;
   uint32_t disable_sub_mode;
   uint32_t en_ime_overw_dis_subm;
   uint32_t ime_overw_dis_subm_no;

   switch (preset) {
   case MMLIB_ENC_SPEED_QUALITY_PRESET_SPEED:
      force_zero_point_center = 0;
      search_range_x = 16;
      search_range_y = 16;
      search1_range_x = 16;
      search1_range_y = 16;
      enable_amd = 0;
      disable_sub_mode = 254;
      en_ime_overw_dis_subm = 0;
      ime_overw_dis_subm_no = 0;
      break;
   case MMLIB_ENC_SPEED_QUALITY_PRESET_QUALITY:
      force_zero_point_center = 1;
      search_range_x = 36;
      search_range_y = 36;
      search1_range_x = 36;
      search1_range_y = 36;
      enable_amd = 1;
      disable_sub_mode = 0;
      en_ime_overw_dis_subm = 0;
      ime_overw_dis_subm_no = 0;
      break;
   case MMLIB_ENC_SPEED_QUALITY_PRESET_BALANCED:
   default:
      force_zero_point_center = 0;
      search_range_x = 16;
      search_range_y = 16;
      search1_range_x = 16;
      search1_range_y = 16;
      enable_amd = 0;
      disable_sub_mode = 120;
      en_ime_overw_dis_subm = 1;
      ime_overw_dis_subm_no = 1;
      break;
   }

   enc_begin(RVCE_ENC_COMMAND_CONFIG_MOTION_ESTIMATION);
   enc_cs(ime_decimation_search);
   enc_cs(motion_est_half_pixel);
   enc_cs(motion_est_quarter_pixel);
   enc_cs(disable_favor_pmv_point);
   enc_cs(force_zero_point_center);
   enc_cs(lsmvert);
   enc_cs(search_range_x);
   enc_cs(search_range_y);
   enc_cs(search1_range_x);
   enc_cs(search1_range_y);
   enc_cs(disable_16x16_frame1);
   enc_cs(disable_satd);
   enc_cs(enable_amd);
   enc_cs(disable_sub_mode);
   enc_cs(ime_skip_x);
   enc_cs(ime_skip_y);
   enc_cs(en_ime_overw_dis_subm);
   enc_cs(ime_overw_dis_subm_no);
   enc_cs(ime2_search_range_x);
   enc_cs(ime2_search_range_y);
   enc_cs(parallel_mode_speedup_enable);
   enc_cs(fme0_enc_disable_sub_mode);
   enc_cs(fme1_enc_disable_sub_mode);
   enc_cs(ime_sw_speedup_enable);
   enc_end();
}

static void
vce_enc_rdo(struct cmd_buffer *cmd_buf)
{
   enc_begin(RVCE_ENC_COMMAND_CONFIG_RDO);
   enc_cs(0); /* disable_tbe_pred_i_frame */
   enc_cs(0); /* disable_tbe_pred_p_frame */
   enc_cs(0); /* use_fme_interpol_y */
   enc_cs(0); /* use_fme_interpol_uv */
   enc_cs(0); /* use_fme_intrapol_y */
   enc_cs(0); /* use_fme_intrapol_uv */
   enc_cs(0); /* use_fme_interpol_y_1 */
   enc_cs(0); /* use_fme_interpol_uv_1 */
   enc_cs(0); /* use_fme_intrapol_y_1 */
   enc_cs(0); /* use_fme_intrapol_uv_1 */
   enc_cs(0); /* 16x16_cost_adj */
   enc_cs(0); /* skip_cost_adj */
   enc_cs(0); /* force_16x16_skip */
   enc_cs(0); /* disable_threshold_calc_a */
   enc_cs(0); /* luma_coeff_cost */
   enc_cs(0); /* luma_mb_coeff_cost */
   enc_cs(0); /* chroma_coeff_cost */
   enc_end();
}

static void
vce_enc_pic_control(struct cmd_buffer *cmd_buf, struct ac_video_enc_avc *param)
{
   int32_t alpha = param->p_slice_header_param->slice_alpha_c0_offset_div2 * 2;
   int32_t beta = param->p_slice_header_param->slice_beta_offset_div2 * 2;

   /* PPS always has deblocking_filter_control_present_flag=1, but FW only
    * writes the deblocking syntax when disabled or an offset is non-zero. */
   if (!param->p_slice_header_param->disable_deblocking_filter_idc && !alpha && !beta)
      beta = -2; /* slice_beta_offset_div2 = -1 */

   enc_begin(RVCE_ENC_COMMAND_CONFIG_PIC_CONTROL);
   enc_cs(param->p_pps_param->constrained_intra_pred_flag ? 1 : 0);
   enc_cs(param->p_pps_param->cabac_enable ? 1 : 0);
   enc_cs(param->p_slice_header_param->cabac_init_idc);
   enc_cs(param->p_slice_header_param->disable_deblocking_filter_idc);
   enc_cs(beta);
   enc_cs(alpha);
   enc_cs(param->p_sps_param->frame_crop_left_offset);
   enc_cs(param->p_sps_param->frame_crop_right_offset);
   enc_cs(param->p_sps_param->frame_crop_top_offset);
   enc_cs(param->p_sps_param->frame_crop_bottom_offset);
   enc_cs(param->p_encode_param->slice_size);
   enc_cs(0); /* intra_refresh_num_mbs_per_slot */
   enc_cs(0); /* force_intra_refresh */
   enc_cs(0); /* force_imb_period */
   enc_cs(param->p_sps_param->pic_order_cnt_type);
   enc_cs(param->p_sps_param->log2_max_pic_order_cnt_lsb_minus4);
   enc_cs(param->p_pps_param->seq_parameter_set_id);
   enc_cs(param->p_slice_header_param->pic_parameter_set_id);
   enc_cs(param->p_sps_param->constraint_set_flags);
   enc_cs(0); /* b_pic_pattern */
   enc_cs(0); /* weight_pred_mode_b_picture */
   enc_cs(1); /* number_of_reference_frames */
   enc_cs(param->p_sps_param->max_num_ref_frames);
   enc_cs(param->p_pps_param->num_ref_idx_l0_default_active_minus1 + 1);
   enc_cs(param->p_pps_param->num_ref_idx_l1_default_active_minus1 + 1);
   enc_cs(1); /* slice_mode */
   enc_cs(0); /* max_slice_size */
   enc_end();
}

static void
vce_enc_context_buffer(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   enc_begin(RVCE_ENC_COMMAND_ENCODE_CONTEXT_BUFFER);
   enc_cs(cmd->context_va >> 32);
   enc_cs(cmd->context_va);
   enc_end();
}

static void
vce_enc_feedback_buffer(struct cmd_buffer *cmd_buf, uint64_t feedback_va)
{
   enc_begin(RVCE_ENC_COMMAND_FEEDBACK_BUFFER);
   enc_cs(feedback_va >> 32);
   enc_cs(feedback_va);
   enc_cs(1); /* feedback_ring_size */
   enc_end();
}

static void
vce_enc_bitstream_buffer(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   enc_begin(RVCE_ENC_COMMAND_VIDEO_BITSTREAM_BUFFER);
   enc_cs(cmd->bitstream_va >> 32);
   enc_cs(cmd->bitstream_va);
   enc_cs(cmd->bitstream_size);
   enc_end();
}

static void
vce_enc_auxiliary_buffer(struct cmd_buffer *cmd_buf)
{
   uint32_t aux_offset = 0;

   if (!cmd_buf->enc->dual_pipe)
      return;

   enc_begin(RVCE_ENC_COMMAND_AUXILIARY_BUFFER);
   for (uint32_t i = 0; i < 8; ++i) {
      enc_cs(aux_offset);
      aux_offset += RVCE_MAX_BITSTREAM_OUTPUT_ROW_SIZE;
   }
   for (uint32_t i = 0; i < 8; ++i)
      enc_cs(RVCE_MAX_BITSTREAM_OUTPUT_ROW_SIZE);
   enc_end();
}

static void
vce_enc_sei_message(struct cmd_buffer *cmd_buf, mmlib_enc_avc_picture_type picture_type)
{
   if (cmd_buf->enc->info->drm_minor < 66 || cmd_buf->enc->info->family >= CHIP_TONGA)
      return;

   enc_begin(RVCE_ENC_COMMAND_SEI_MESSAGE);
   enc_cs(1); /* insert_sei */
   enc_cs(1); /* sei_size */
   enc_end();
}

static void
vce_enc_encode(struct cmd_buffer *cmd_buf, struct ac_video_enc_encode_cmd *cmd)
{
   mmlib_enc_avc_encode_param *param = cmd->codec_param.avc.p_encode_param;
   mmlib_enc_avc_slice_header_param *slice = cmd->codec_param.avc.p_slice_header_param;
   struct vce_enc_dpb_sizes sizes;
   uint32_t offset = 0;
   uint32_t dpb_idx = 0;

   vce_enc_query_dpb_sizes(cmd->dpb_width, cmd->dpb_height, &sizes);

   if (cmd_buf->enc->dual_pipe)
      offset += RVCE_MAX_AUX_BUFFER_NUM * RVCE_MAX_BITSTREAM_OUTPUT_ROW_SIZE * 2;

   enc_begin(RVCE_ENC_COMMAND_ENCODE);
   enc_cs(0); /* insert_headers */
   enc_cs(0); /* picture_structure */
   enc_cs(cmd->bitstream_size);
   enc_cs(0); /* force_refresh_map */
   enc_cs(0); /* insert_aud */
   enc_cs(0); /* end_of_sequence */
   enc_cs(0); /* end_of_stream */
   enc_cs(cmd->encode_surface.planes[0].va >> 32);
   enc_cs(cmd->encode_surface.planes[0].va);
   enc_cs(cmd->encode_surface.planes[1].va >> 32);
   enc_cs(cmd->encode_surface.planes[1].va);

   if (cmd_buf->enc->info->gfx_level >= GFX9) {
      enc_cs(align(cmd->encode_surface.planes[0].surf->u.gfx9.surf_height, 16));
      enc_cs(cmd->encode_surface.planes[0].surf->u.gfx9.surf_pitch * cmd->encode_surface.planes[0].surf->bpe);
      enc_cs(cmd->encode_surface.planes[1].surf->u.gfx9.surf_pitch * cmd->encode_surface.planes[1].surf->bpe);
   } else {
      enc_cs(align(cmd->encode_surface.planes[0].surf->u.legacy.level[0].nblk_y, 16));
      enc_cs(cmd->encode_surface.planes[0].surf->u.legacy.level[0].nblk_x * cmd->encode_surface.planes[0].surf->bpe);
      enc_cs(cmd->encode_surface.planes[1].surf->u.legacy.level[0].nblk_x * cmd->encode_surface.planes[1].surf->bpe);
   }

   enc_cs((cmd_buf->enc->fw_version >= 50 ? !cmd_buf->enc->dual_pipe : 0) << 16);
   enc_cs(0); /* input_pic_tile_config */
   enc_cs(pic_type(param->picture_type));
   enc_cs(param->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_IDR ? 1 : 0);
   enc_cs(slice->idr_pic_id);
   enc_cs(0); /* mgs_key_pic */
   enc_cs(slice->is_reference_flag ? 1 : 0);
   enc_cs(0); /* temporal_layer_index */
   enc_cs(slice->num_ref_idx_active_override_flag ? 1 : 0);
   enc_cs(slice->num_ref_idx_l0_active_minus1);
   enc_cs(slice->num_ref_idx_l1_active_minus1);

   for (uint32_t i = 0; i < 4; i++) {
      mmlib_enc_avc_ref_pic_mod_operation *op = &slice->ref_list0_mod_operations[i];
      switch (op->operation) {
      case MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_SHORT_TERM_SUBTRACT:
         enc_cs(1);
         enc_cs(op->abs_diff_pic_num_minus1);
         break;
      case MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_LONG_TERM:
         enc_cs(2);
         enc_cs(op->long_term_pic_num);
         break;
      case MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_END:
      default:
         enc_cs(0);
         enc_cs(0);
         break;
      }
   }

   if (param->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_IDR) {
      enc_cs(slice->long_term_reference_flag ? 6 : 0);
      for (uint32_t i = 0; i < 11; i++)
         enc_cs(0);
   } else {
      for (uint32_t i = 0; i < 4; i++) {
         mmlib_enc_avc_ref_pic_marking_operation *op = &slice->ref_pic_marking_operations[i];
         uint32_t num = 0;
         uint32_t idx = 0;
         switch (op->operation) {
         case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_SHORT_TERM:
            num = op->difference_of_pic_nums_minus1;
            break;
         case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_LONG_TERM:
            num = op->long_term_pic_num;
            break;
         case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_MARK_LONG_TERM:
            num = op->difference_of_pic_nums_minus1;
            idx = op->long_term_frame_idx;
            break;
         case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_SET_MAX_LONG_TERM_INDEX:
            idx = op->max_long_term_frame_idx_plus1;
            break;
         case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_MARK_CURRENT_AS_LONG_TERM:
            idx = op->long_term_frame_idx;
            break;
         default:
            break;
         }
         enc_cs(op->operation);
         enc_cs(num);
         enc_cs(idx);
      }
   }

   for (uint32_t i = 0; i < 8; ++i)
      enc_cs(0);

   /* L0[0] ref pic */
   enc_cs(0); /* picture_structure */
   if (param->num_list0_reference_pictures) {
      enc_cs(pic_type(param->pp_list0_reference_pictures[0]->picture_type));
      enc_cs(param->pp_list0_reference_pictures[0]->frame_num);
      enc_cs(param->pp_list0_reference_pictures[0]->picture_order_cnt);
      dpb_idx = param->pp_list0_reference_pictures[0]->reference_picture_index;
      enc_cs(offset + (sizes.luma + sizes.chroma) * dpb_idx);
      enc_cs(offset + (sizes.luma + sizes.chroma) * dpb_idx + sizes.luma);
   } else {
      enc_cs(0);
      enc_cs(0);
      enc_cs(0);
      enc_cs(0xffffffff);
      enc_cs(0xffffffff);
   }

   /* L0[1] ref pic */
   enc_cs(0);
   enc_cs(0);
   enc_cs(0);
   enc_cs(0);
   enc_cs(0xffffffff);
   enc_cs(0xffffffff);
   /* L1 ref pic */
   enc_cs(0);
   enc_cs(0);
   enc_cs(0);
   enc_cs(0);
   enc_cs(0xffffffff);
   enc_cs(0xffffffff);

   dpb_idx = param->reconstructed_picture_index;
   enc_cs(offset + (sizes.luma + sizes.chroma) * dpb_idx);
   enc_cs(offset + (sizes.luma + sizes.chroma) * dpb_idx + sizes.luma);
   enc_cs(0); /* coloc_buffer_offset */
   enc_cs(0); /* recon_ref_base_pic_luma_offset */
   enc_cs(0); /* recon_ref_base_pic_chroma_offset */
   enc_cs(0); /* ref_base_pic_luma_offset */
   enc_cs(0); /* ref_base_pic_chroma_offset */
   enc_cs(cmd_buf->enc->picture_count++);
   enc_cs(slice->frame_num);
   enc_cs(slice->picture_order_count);
   enc_cs(cmd->gop_i_remain);
   enc_cs(cmd->gop_p_remain);
   enc_cs(0); /* num_b_pic_remain_in_rcgop */
   enc_cs(0); /* num_ir_pic_remain_in_rcgop */
   enc_cs(0); /* enable_intra_refresh */
   if (cmd_buf->enc->fw_version >= 52) {
      for (uint32_t i = 0; i < 10; i++)
         enc_cs(0);
   }
   enc_end();
}

static int
vce_enc_build_init_cmd(struct ac_video_enc *encoder, struct ac_video_enc_init_cmd *cmd)
{
   struct ac_vce_encoder *enc = (struct ac_vce_encoder *)encoder;

   struct cmd_buffer cmd_buf = {
      .enc = enc,
      .cs = {
         .max_dw = encoder->max_cmd_dw,
         .buf = cmd->cmd_buffer,
      },
      .aligned_width = cmd->aligned_width,
      .aligned_height = cmd->aligned_height,
      .total_ib_size = cmd->ib_offset,
   };

   if (!cmd_buf.total_ib_size)
      vce_enc_session(&cmd_buf);

   uint32_t op = cmd->initialize ? RVCE_TASK_OPERATION_CREATE_SESSION : RVCE_TASK_OPERATION_CONFIG;
   vce_enc_task_info(&cmd_buf, op, 0xffffffff);

   if (cmd->initialize) {
      vce_enc_create(&cmd_buf, cmd->profile, cmd->level);
      vce_enc_config_extension(&cmd_buf);
   }

   if (cmd->config) {
      vce_enc_rate_control(&cmd_buf, cmd->config, cmd->gop_size);
      vce_enc_rdo(&cmd_buf);
   }

   if (cmd->config || cmd->quality_preset != MMLIB_ENC_SPEED_QUALITY_PRESET_NOT_SET)
      vce_enc_motion_estimation(&cmd_buf, cmd->quality_preset);

   if (enc->info->family < CHIP_TONGA)
      vce_enc_feedback_buffer(&cmd_buf, cmd->session_va);

   *cmd_buf.task_offset = cmd_buf.total_ib_size;
   cmd->out.cmd_dw = cmd_buf.cs.cdw;
   return 0;
}

static int
vce_enc_build_destroy_cmd(struct ac_video_enc *encoder, struct ac_video_enc_destroy_cmd *cmd)
{
   struct ac_vce_encoder *enc = (struct ac_vce_encoder *)encoder;

   struct cmd_buffer cmd_buf = {
      .enc = enc,
      .cs = {
         .max_dw = encoder->max_cmd_dw,
         .buf = cmd->cmd_buffer,
      },
      .total_ib_size = cmd->ib_offset,
   };

   if (!cmd_buf.total_ib_size)
      vce_enc_session(&cmd_buf);

   vce_enc_task_info(&cmd_buf, RVCE_TASK_OPERATION_DESTROY_SESSION, 0xffffffff);
   if (enc->info->family < CHIP_TONGA)
      vce_enc_feedback_buffer(&cmd_buf, cmd->session_va);
   vce_enc_destroy(&cmd_buf);

   *cmd_buf.task_offset = cmd_buf.total_ib_size;
   cmd->out.cmd_dw = cmd_buf.cs.cdw;
   return 0;
}

static int
vce_enc_build_encode_cmd(struct ac_video_enc *encoder, struct ac_video_enc_encode_cmd *cmd)
{
   struct ac_vce_encoder *enc = (struct ac_vce_encoder *)encoder;
   mmlib_enc_avc_encode_param *param = cmd->codec_param.avc.p_encode_param;
   uint32_t profile_idc;
   uint32_t level_idc;

   struct cmd_buffer cmd_buf = {
      .enc = enc,
      .cs = {
         .max_dw = encoder->max_cmd_dw,
         .buf = cmd->cmd_buffer,
      },
      .aligned_width = (param->pic_width_in_mbs_minus1 + 1) * 16,
      .aligned_height = (param->pic_height_in_map_units_minus1 + 1) * 16,
      .total_ib_size = cmd->ib_offset,
   };

   switch (cmd->codec_param.avc.p_sps_param->profile) {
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
   level_idc = cmd->codec_param.avc.p_sps_param->level;

   if (!cmd_buf.total_ib_size)
      vce_enc_session(&cmd_buf);

   if (param->initialize) {
      vce_enc_task_info(&cmd_buf, RVCE_TASK_OPERATION_CREATE_SESSION, 0xffffffff);
      vce_enc_create(&cmd_buf, profile_idc, level_idc);
      vce_enc_config_extension(&cmd_buf);
      *cmd_buf.task_offset = cmd_buf.total_ib_size;
   }

   if (param->p_rate_quality_control_config) {
      vce_enc_task_info(&cmd_buf, RVCE_TASK_OPERATION_CONFIG, 0xffffffff);
      vce_enc_rate_control(&cmd_buf, param->p_rate_quality_control_config, cmd->gop_size);
      vce_enc_motion_estimation(&cmd_buf, param->speed_quality_preset);
      vce_enc_rdo(&cmd_buf);
      *cmd_buf.task_offset = cmd_buf.total_ib_size;
   }

   vce_enc_task_info(&cmd_buf, RVCE_TASK_OPERATION_ENCODE, 0);
   if (false) /* FIXME: Needs kernel change to allow multiple create commands */
      vce_enc_create(&cmd_buf, profile_idc, level_idc);
   vce_enc_config_extension(&cmd_buf);

   vce_enc_pic_control(&cmd_buf, &cmd->codec_param.avc);
   vce_enc_context_buffer(&cmd_buf, cmd);
   vce_enc_bitstream_buffer(&cmd_buf, cmd);
   vce_enc_auxiliary_buffer(&cmd_buf);
   vce_enc_sei_message(&cmd_buf, param->picture_type);
   vce_enc_encode(&cmd_buf, cmd);
   vce_enc_feedback_buffer(&cmd_buf, cmd->feedback_va);

   *cmd_buf.task_offset = cmd_buf.total_ib_size;
   cmd->out.cmd_dw = cmd_buf.cs.cdw;
   return 0;
}

static void
vce_destroy(struct ac_video_enc *encoder)
{
   FREE(encoder);
}

static uint32_t
get_stream_handle()
{
   static struct ac_uvd_stream_handle stream_handle;
   if (!stream_handle.base)
      ac_uvd_init_stream_handle(&stream_handle);
   return ac_uvd_alloc_stream_handle(&stream_handle);
}

static bool
is_dual_pipe(const struct radeon_info *info)
{
   return info->family >= CHIP_TONGA && info->family != CHIP_STONEY &&
          info->family != CHIP_POLARIS11 && info->family != CHIP_POLARIS12 &&
          info->family != CHIP_VEGAM;
}

uint32_t
ac_vce_enc_dpb_size(const struct radeon_info *info, struct ac_video_enc_session_param *param)
{
   uint32_t size = 0;
   struct vce_enc_dpb_sizes sizes;

   vce_enc_query_dpb_sizes(param->max_width, param->max_height, &sizes);

   if (is_dual_pipe(info))
      size += RVCE_MAX_AUX_BUFFER_NUM * RVCE_MAX_BITSTREAM_OUTPUT_ROW_SIZE * 2;

   size += sizes.luma * MAX2(2, param->max_num_ref);
   size += sizes.chroma * MAX2(2, param->max_num_ref);

   return size;
}

void
ac_vce_enc_read_feedback(const struct radeon_info *info, struct ac_video_enc_feedback *feedback)
{
   uint32_t *fb = feedback->feedback_ptr;
   feedback->out.task_id = 0;
   feedback->out.status = fb[0];
   feedback->out.bitstream_offset = fb[26] ? (fb[25] - fb[3]) / 8 + fb[26] + 1 : 0;
   feedback->out.bitstream_size = fb[4] - fb[9] - feedback->out.bitstream_offset;
}

struct ac_video_enc *
ac_vce_create_video_encoder(const struct radeon_info *info, struct ac_video_enc_session_param *param)
{
   struct ac_vce_encoder *enc = CALLOC_STRUCT(ac_vce_encoder);
   if (!enc)
      return NULL;

   enc->info = info;
   enc->fw_version = (info->vce_fw_version & (0xff << 24)) >> 24;
   enc->stream_handle = get_stream_handle();
   enc->dual_pipe = is_dual_pipe(info);

   enc->base.ip_type = AMD_IP_VCE;
   enc->base.param = *param;
   enc->base.max_cmd_dw = 512;
   enc->base.max_create_cmd_dw = 64;
   enc->base.max_destroy_cmd_dw = 32;
   enc->base.max_encode_cmd_dw = 256;
   enc->base.destroy = vce_destroy;
   enc->base.build_init_cmd = vce_enc_build_init_cmd;
   enc->base.build_destroy_cmd = vce_enc_build_destroy_cmd;
   enc->base.build_encode_cmd = vce_enc_build_encode_cmd;

   return &enc->base;
}
