/*
 * Copyright 2025 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "si_video_enc.h"
#include "si_pipe.h"
#include "si_video.h"
#include "si_video_bitstream.h"
#include "util/u_video.h"
#include "vl/vl_video_buffer.h"
#include "ac_debug.h"
#include "ac_mmlib.h"
#include "gfx/si_gfx.h"

#define ERROR(fmt, args...) \
   do { \
      vid->error = true; \
      mesa_loge("%s:%d %s ENCODER - " fmt "\n", __FILE__, __LINE__, __func__, ##args); \
   } while(0)

struct si_enc_output_unit_segment {
   bool is_slice;
   unsigned size;
   unsigned offset;
};

struct si_enc_feedback_data {
   unsigned num_segments;
   struct si_enc_output_unit_segment segments[];
};

static unsigned enc_profile(enum pipe_video_profile profile)
{
   switch (profile) {
   case PIPE_VIDEO_PROFILE_MPEG4_AVC_BASELINE:
   case PIPE_VIDEO_PROFILE_MPEG4_AVC_CONSTRAINED_BASELINE:
      return MMLIB_ENC_AVC_PROFILE_BASELINE;
   case PIPE_VIDEO_PROFILE_MPEG4_AVC_MAIN:
      return MMLIB_ENC_AVC_PROFILE_MAIN;
   case PIPE_VIDEO_PROFILE_MPEG4_AVC_HIGH:
      return MMLIB_ENC_AVC_PROFILE_HIGH;
   case PIPE_VIDEO_PROFILE_HEVC_MAIN:
      return MMLIB_ENC_HEVC_PROFILE_MAIN;
   case PIPE_VIDEO_PROFILE_HEVC_MAIN_10:
      return MMLIB_ENC_HEVC_PROFILE_MAIN_10;
   case PIPE_VIDEO_PROFILE_AV1_MAIN:
      return MMLIB_ENC_AV1_PROFILE_MAIN;
   default:
      UNREACHABLE("invalid profile");
   }
}

static mmlib_enc_avc_picture_type avc_picture_type(enum pipe_h2645_enc_picture_type type)
{
   switch (type) {
   case PIPE_H2645_ENC_PICTURE_TYPE_P:
      return MMLIB_ENC_AVC_PICTURE_TYPE_P;
   case PIPE_H2645_ENC_PICTURE_TYPE_B:
      return MMLIB_ENC_AVC_PICTURE_TYPE_B;
   case PIPE_H2645_ENC_PICTURE_TYPE_I:
      return MMLIB_ENC_AVC_PICTURE_TYPE_I;
   case PIPE_H2645_ENC_PICTURE_TYPE_IDR:
      return MMLIB_ENC_AVC_PICTURE_TYPE_IDR;
   case PIPE_H2645_ENC_PICTURE_TYPE_SKIP:
      return MMLIB_ENC_AVC_PICTURE_TYPE_PSKIP;
   default:
      UNREACHABLE("invalid picture type");
   }
}

static mmlib_enc_hevc_picture_type hevc_picture_type(enum pipe_h2645_enc_picture_type type)
{
   switch (type) {
   case PIPE_H2645_ENC_PICTURE_TYPE_P:
      return MMLIB_ENC_HEVC_PICTURE_TYPE_P;
   case PIPE_H2645_ENC_PICTURE_TYPE_B:
      return MMLIB_ENC_HEVC_PICTURE_TYPE_B;
   case PIPE_H2645_ENC_PICTURE_TYPE_I:
      return MMLIB_ENC_HEVC_PICTURE_TYPE_I;
   case PIPE_H2645_ENC_PICTURE_TYPE_IDR:
      return MMLIB_ENC_HEVC_PICTURE_TYPE_IDR;
   case PIPE_H2645_ENC_PICTURE_TYPE_SKIP:
      return MMLIB_ENC_HEVC_PICTURE_TYPE_PSKIP;
   default:
      UNREACHABLE("invalid picture type");
   }
}

static mmlib_enc_av1_frame_type av1_frame_type(enum pipe_av1_enc_frame_type type)
{
   switch (type) {
   case PIPE_AV1_ENC_FRAME_TYPE_KEY:
      return MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME;
   case PIPE_AV1_ENC_FRAME_TYPE_INTER:
      return MMLIB_ENC_AV1_FRAME_TYPE_INTER_FRAME;
   case PIPE_AV1_ENC_FRAME_TYPE_INTRA_ONLY:
      return MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME;
   case PIPE_AV1_ENC_FRAME_TYPE_SWITCH:
      return MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME;
   default:
      UNREACHABLE("invalid frame type");
   }
}

static mmlib_enc_rate_control_method rate_control_method(enum pipe_h2645_enc_rate_control_method method)
{
   switch (method) {
   case PIPE_H2645_ENC_RATE_CONTROL_METHOD_DISABLE:
      return MMLIB_ENC_RATE_CONTROL_METHOD_NONE;
   case PIPE_H2645_ENC_RATE_CONTROL_METHOD_CONSTANT:
   case PIPE_H2645_ENC_RATE_CONTROL_METHOD_CONSTANT_SKIP:
      return MMLIB_ENC_RATE_CONTROL_METHOD_CBR;
   case PIPE_H2645_ENC_RATE_CONTROL_METHOD_VARIABLE:
   case PIPE_H2645_ENC_RATE_CONTROL_METHOD_VARIABLE_SKIP:
      return MMLIB_ENC_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR;
   case PIPE_H2645_ENC_RATE_CONTROL_METHOD_QUALITY_VARIABLE:
      return MMLIB_ENC_RATE_CONTROL_METHOD_QUALITY_VBR;
   default:
      UNREACHABLE("invalid rate control method");
   }
}

static unsigned count_ref_frames(uint8_t *ref_list, unsigned size)
{
   unsigned count = 0;
   while (count < size && ref_list[count] != PIPE_H2645_LIST_REF_INVALID_ENTRY)
      count++;
   return count;
}

static void si_enc_begin_frame(struct pipe_video_codec *encoder, struct pipe_video_buffer *target,
                               struct pipe_picture_desc *picture)
{
   struct si_video_enc *vid = (struct si_video_enc *)encoder;

   vid->bs_buffer = NULL;
   si_resource_reference(&vid->qp_map, NULL);
}

static void si_enc_encode_bitstream(struct pipe_video_codec *encoder,
                                    struct pipe_video_buffer *source,
                                    struct pipe_resource *destination,
                                    void **feedback)
{
   struct si_video_enc *vid = (struct si_video_enc *)encoder;

   if (vid->error)
      return;

   struct si_vid_enc_fb_buffer *fb = CALLOC_STRUCT(si_vid_enc_fb_buffer);
   if (!fb) {
      ERROR("Failed to allocate feedback");
      return;
   }

   uint32_t size = vid->caps->feedback_size + vid->caps->statistics_size;
   fb->res = si_vid_create_buffer(vid->screen, PIPE_USAGE_STAGING, 0, size);
   if (!fb->res) {
      ERROR("Failed to create feedback buffer");
      FREE(fb);
      return;
   }

   vid->bs_buffer = si_resource(destination);
   *feedback = vid->fb = fb;
}

static int si_enc_flush(struct si_video_enc *vid, unsigned flags, struct pipe_fence_handle **fence)
{
   struct si_screen *sscreen = (struct si_screen *)vid->screen;

   if (sscreen->debug_flags & DBG(IB)) {
      struct ac_ib_parser ib_parser = {
         .f = stderr,
         .ib = vid->cs.current.buf,
         .num_dw = vid->cs.current.cdw,
         .gfx_level = sscreen->info.gfx_level,
         .vcn_version = sscreen->info.vcn_ip_version,
         .family = sscreen->info.family,
         .ip_type = vid->enc->ip_type,
      };
      ac_parse_ib(&ib_parser, "IB");
   }

   return vid->ws->cs_flush(&vid->cs, flags, fence);
}

static int si_enc_process_frame(struct pipe_video_codec *encoder,
                                struct pipe_video_buffer *source,
                                const struct pipe_vpp_desc *vpp)
{
   struct si_video_enc *vid = (struct si_video_enc *)encoder;
   struct si_screen *sscreen = (struct si_screen *)vid->screen;
   struct si_texture *tex = (struct si_texture *)((struct vl_video_buffer *)source)->resources[0];
   enum pipe_format src_format = source->buffer_format;
   enum pipe_format dst_format = vpp->dst->buffer_format;

   if (!vid->caps->efc || sscreen->multimedia_debug_flags & DBG(NO_EFC))
      return 1;

   if (vpp->orientation != PIPE_VIDEO_VPP_ORIENTATION_DEFAULT ||
       vpp->blend.mode != PIPE_VIDEO_VPP_BLEND_MODE_NONE)
      return 1;

   if (vpp->src_region.x0 || vpp->src_region.y0 ||
       vpp->dst_region.x0 || vpp->dst_region.y0 ||
       vpp->src_region.x1 != vpp->dst_region.x1 ||
       vpp->src_region.y1 != vpp->dst_region.y1)
      return 1;

   if (vpp->in_color_primaries != vpp->out_color_primaries ||
       vpp->in_transfer_characteristics != vpp->out_transfer_characteristics ||
       (vpp->out_matrix_coefficients != PIPE_VIDEO_VPP_MCF_BT709 &&
        vpp->out_matrix_coefficients != PIPE_VIDEO_VPP_MCF_BT2020_NCL))
      return 1;

   if (vpp->out_chroma_siting & (PIPE_VIDEO_VPP_CHROMA_SITING_VERTICAL_BOTTOM |
                                 PIPE_VIDEO_VPP_CHROMA_SITING_HORIZONTAL_CENTER))
      return 1;

   /* DCC not supported */
   if (tex->surface.meta_offset)
      return 1;

   const bool input_8bit =
      src_format == PIPE_FORMAT_B8G8R8A8_UNORM ||
      src_format == PIPE_FORMAT_B8G8R8X8_UNORM ||
      src_format == PIPE_FORMAT_R8G8B8A8_UNORM ||
      src_format == PIPE_FORMAT_R8G8B8X8_UNORM;

   const bool input_10bit =
      src_format == PIPE_FORMAT_B10G10R10A2_UNORM ||
      src_format == PIPE_FORMAT_B10G10R10X2_UNORM ||
      src_format == PIPE_FORMAT_R10G10B10A2_UNORM ||
      src_format == PIPE_FORMAT_R10G10B10X2_UNORM;

   /* Unsupported input format */
   if (!input_8bit && !input_10bit)
      return 1;

   if (input_8bit && dst_format != PIPE_FORMAT_NV12)
      return 1;

   if (input_10bit && dst_format != PIPE_FORMAT_NV12 && dst_format != PIPE_FORMAT_P010)
      return 1;

   vid->efc_target = source;
   vid->efc_param.color_format_conversion_formats = vpp->out_matrix_coefficients == PIPE_VIDEO_VPP_MCF_BT2020_NCL ?
      MMLIB_ENC_COLOR_FORMAT_CONVERSION_G2084BT2020_TO_G2084BT2020 : MMLIB_ENC_COLOR_FORMAT_CONVERSION_G22BT709_TO_G22BT709;
   vid->efc_param.output_color_integer_range = vpp->out_color_range == PIPE_VIDEO_VPP_CHROMA_COLOR_RANGE_FULL ?
      MMLIB_ENC_COLOR_INTEGER_RANGE_FULL : MMLIB_ENC_COLOR_INTEGER_RANGE_STUDIO;
   vid->efc_param.output_chroma_location = vpp->out_chroma_siting & PIPE_VIDEO_VPP_CHROMA_SITING_VERTICAL_TOP ?
      MMLIB_ENC_CHROMA_LOCATION_CO_SITE : MMLIB_ENC_CHROMA_LOCATION_INTERSTITIAL;
   return 0;
}

static unsigned get_header(struct si_video_enc *vid,
                           struct pipe_enc_raw_header *header,
                           uint8_t *out)
{
   struct ac_video_bitstream bs;
   ac_video_bs_reset(&bs, out, NULL);

   if (vid->enc->param.codec == AC_VIDEO_CODEC_AVC) {
      /* Startcode may be 3 or 4 bytes. */
      const uint8_t nal_byte = header->buffer[header->buffer[2] == 0x1 ? 3 : 4];
      if (header->type == PIPE_H264_NAL_SPS) {
         struct pipe_h264_enc_seq_param sps = vid->avc.desc->seq;
         if (vid->caps->avc.log2_max_frame_num_3)
            sps.log2_max_frame_num_minus4 = 3;
         if (vid->caps->avc.log2_pic_order_cnt_lsb_0)
            sps.log2_max_pic_order_cnt_lsb_minus4 = 0;
         si_video_bs_h264_sps(&bs, nal_byte, &sps);
      } else if (header->type == PIPE_H264_NAL_PPS) {
         struct pipe_h264_enc_pic_control pps = vid->avc.desc->pic_ctrl;
         pps.weighted_bipred_idc = vid->avc.pps_param.weighted_bi_pred_mode ? 2 : 0;
         pps.transform_8x8_mode_flag = vid->avc.pps_param.transform_8x8_mode_flag;
         pps.deblocking_filter_control_present_flag = vid->avc.pps_param.deblocking_filter_control_present_flag;
         pps.chroma_qp_index_offset = vid->avc.pps_param.chroma_qp_index_offset;
         si_video_bs_h264_pps(&bs, nal_byte, &pps);
      }
   } else if (vid->enc->param.codec == AC_VIDEO_CODEC_HEVC) {
      if (header->type == PIPE_H265_NAL_VPS) {
         si_video_bs_hevc_vps(&bs, &vid->hevc.desc->vid);
      } else if (header->type == PIPE_H265_NAL_SPS) {
         struct pipe_h265_enc_seq_param sps = vid->hevc.desc->seq;
         uint32_t width_correction = vid->hevc.sps_param.pic_width_in_luma_samples - sps.pic_width_in_luma_samples;
         uint32_t height_correction = vid->hevc.sps_param.pic_height_in_luma_samples - sps.pic_height_in_luma_samples;
         sps.pic_width_in_luma_samples += width_correction;
         sps.pic_height_in_luma_samples += height_correction;
         if (width_correction || height_correction) {
            if (sps.conformance_window_flag) {
               sps.conf_win_right_offset += width_correction / 2;
               sps.conf_win_bottom_offset += height_correction / 2;
            } else {
               sps.conformance_window_flag = 1;
               sps.conf_win_left_offset = 0;
               sps.conf_win_right_offset = width_correction / 2;
               sps.conf_win_top_offset = 0;
               sps.conf_win_bottom_offset = height_correction / 2;
            }
         }
         sps.log2_min_luma_coding_block_size_minus3 = vid->hevc.sps_param.log2_min_luma_coding_block_size_minus3;
         sps.log2_diff_max_min_luma_coding_block_size = vid->hevc.sps_param.log2_diff_max_min_luma_coding_block_size;
         sps.log2_min_transform_block_size_minus2 = vid->hevc.sps_param.log2_min_luma_transform_block_size_minus2;
         sps.log2_diff_max_min_transform_block_size = vid->hevc.sps_param.log2_diff_max_min_luma_transform_block_size;
         sps.max_transform_hierarchy_depth_inter = vid->hevc.sps_param.max_transform_hierarchy_depth_inter;
         sps.max_transform_hierarchy_depth_intra = vid->hevc.sps_param.max_transform_hierarchy_depth_intra;
         sps.sample_adaptive_offset_enabled_flag = vid->hevc.sps_param.sample_adaptive_offset_enabled_flag;
         sps.sps_temporal_mvp_enabled_flag = vid->hevc.sps_param.sps_temporal_mvp_enabled_flag;
         sps.pcm_enabled_flag = vid->hevc.sps_param.pcm_enabled_flag;
         if (vid->caps->hevc.pcm) {
            sps.pcm_sample_bit_depth_luma_minus1 = sps.bit_depth_luma_minus8 + 7;
            sps.pcm_sample_bit_depth_chroma_minus1 = sps.bit_depth_chroma_minus8 + 7;
            sps.log2_diff_max_min_pcm_luma_coding_block_size = 0;
            sps.log2_min_pcm_luma_coding_block_size_minus3 =
               MIN2(sps.log2_diff_max_min_luma_coding_block_size + sps.log2_min_luma_coding_block_size_minus3, 2);
            sps.pcm_loop_filter_disabled_flag =
               !sps.sample_adaptive_offset_enabled_flag && vid->hevc.pps_param.pps_deblocking_filter_disabled_flag;
         }
         si_video_bs_hevc_sps(&bs, &sps);
      } else if (header->type == PIPE_H265_NAL_PPS) {
         struct pipe_h265_enc_pic_param pps = vid->hevc.desc->pic;
         pps.transform_skip_enabled_flag = vid->hevc.pps_param.transform_skip_enabled_flag;
         pps.cu_qp_delta_enabled_flag = 1;
         if (!vid->caps->hevc.diff_cu_qp_delta_depth)
            pps.diff_cu_qp_delta_depth = 0;
         if (!vid->caps->hevc.dependent_slice_segments)
            pps.dependent_slice_segments_enabled_flag = 1;
         si_video_bs_hevc_pps(&bs, &pps);
      }
   } else if (vid->enc->param.codec == AC_VIDEO_CODEC_AV1) {
      if (header->type == 1) { /* SEQUENCE_HEADER */
         struct pipe_av1_enc_seq_param seq = vid->av1.desc->seq;
         seq.pic_width_in_luma_samples = vid->av1.seq_param.max_frame_width_minus1 + 1;
         seq.pic_height_in_luma_samples = vid->av1.seq_param.max_frame_height_minus1 + 1;
         si_video_bs_av1_seq(&bs, header->buffer, &seq);
      }
   }

   return bs.bits_output / 8;
}

static struct si_enc_feedback_data *encode_cmd_get_headers(struct si_video_enc *vid,
                                                           struct util_dynarray *headers,
                                                           unsigned *bs_offset)
{
   unsigned num_slices = 0, num_headers = 0;

   util_dynarray_foreach(headers, struct pipe_enc_raw_header, header) {
      if (header->is_slice)
         num_slices++;
      num_headers++;
   }

   if (!num_headers || !num_slices || num_headers == num_slices)
      return NULL;

   size_t segments_size =
      sizeof(struct si_enc_output_unit_segment) * (num_headers - num_slices + 1);
   struct si_enc_feedback_data *data =
      CALLOC_VARIANT_LENGTH_STRUCT(si_enc_feedback_data, segments_size);
   if (!data)
      return NULL;

   uint8_t *ptr = vid->ws->buffer_map(vid->ws, vid->bs_buffer->buf, NULL,
                                      PIPE_MAP_WRITE | RADEON_MAP_TEMPORARY);
   if (!ptr) {
      ERROR("Can't map bs buffer.");
      FREE(data);
      return NULL;
   }

   unsigned offset = 0;
   struct si_enc_output_unit_segment *slice_segment = NULL;

   util_dynarray_foreach(headers, struct pipe_enc_raw_header, header) {
      if (header->is_slice) {
         if (slice_segment)
            continue;
         slice_segment = &data->segments[data->num_segments];
         slice_segment->is_slice = true;
      } else {
         unsigned size = get_header(vid, header, ptr);
         if (!size) {
            assert(header->buffer);
            memcpy(ptr, header->buffer, header->size);
            size = header->size;
         }
         data->segments[data->num_segments].size = size;
         data->segments[data->num_segments].offset = offset;
         ptr += size;
         offset += size;
      }
      data->num_segments++;
   }

   offset = align(offset, vid->caps->bitstream_address_alignment);
   assert(offset < vid->bs_buffer->buf->size);

   assert(slice_segment);
   slice_segment->offset = offset;

   vid->ws->buffer_unmap(vid->ws, vid->bs_buffer->buf);

   *bs_offset = offset;

   return data;
}

static uint64_t si_enc_buf_address(struct si_video_enc *vid, struct si_resource *buf,
                                   unsigned usage, enum radeon_bo_domain domains)
{
   struct si_screen *sscreen = (struct si_screen *)vid->screen;

   if (!buf)
      return 0;

   if (sscreen->info.is_amdgpu) {
      vid->ws->cs_add_buffer(&vid->cs, buf->buf, usage | RADEON_USAGE_SYNCHRONIZED, 0);
      return buf->gpu_address;
   }

   uint64_t reloc_idx =
      vid->ws->cs_add_buffer(&vid->cs, buf->buf, usage | RADEON_USAGE_SYNCHRONIZED, domains);
   return vid->ws->buffer_get_reloc_offset(buf->buf) | (reloc_idx * 4) << 32;
}

static void si_enc_fill_surface(struct si_video_enc *vid, struct pipe_resource *res,
                                enum pipe_format format, unsigned usage, struct ac_video_surface *surf)
{
   struct si_screen *sscreen = (struct si_screen *)vid->screen;
   struct si_texture *tex = (struct si_texture *)res;

   surf->format = format;
   surf->size += tex->buffer.buf->size;
   surf->num_planes = util_format_get_num_planes(surf->format);

   for (uint32_t i = 0; i < surf->num_planes; i++) {
      assert(tex);
      surf->planes[i].va = si_enc_buf_address(vid, &tex->buffer, RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
      if (sscreen->info.gfx_level >= GFX9) {
         surf->planes[i].va += tex->surface.u.gfx9.surf_offset;
      } else {
         uint64_t offset = (uint64_t)tex->surface.u.legacy.level[0].offset_256B * 256;
         if (sscreen->info.is_amdgpu) {
            surf->planes[i].va += offset;
         } else {
            assert(i != 0 || offset == 0);
            if (i != 0)
               surf->planes[i].va = offset;
         }
      }
      surf->planes[i].surf = &tex->surface;
      tex = (struct si_texture *)tex->buffer.b.b.next;
   }
}

static mmlib_status si_enc_init_encoder(struct si_video_enc *vid, struct ac_video_enc_session_param *param)
{
   struct si_screen *sscreen = (struct si_screen *)vid->screen;
   mmlib_status status = MMLIB_STATUS_OK;

   vid->enc = ac_create_video_encoder(sscreen->mmlib, &sscreen->info, param);
   if (!vid->enc) {
      ERROR("Failed to create video encoder");
      return MMLIB_STATUS_FAIL;
   }

   if (sscreen->info.ip[vid->enc->ip_type].num_instances > 1) {
      vid->ectx = sscreen->b.context_create(&sscreen->b, NULL, PIPE_CONTEXT_COMPUTE_ONLY);
      if (vid->ectx)
         vid->base.context = vid->ectx;
   }

   struct si_context *sctx = (struct si_context *)vid->base.context;
   if (!vid->ws->cs_create(&vid->cs, sctx->ctx, vid->enc->ip_type, NULL, NULL)) {
      ERROR("Failed to create command submission context");
      vid->enc->destroy(vid->enc);
      vid->enc = NULL;
      return MMLIB_STATUS_FAIL;
   }

   if (vid->caps->session_size) {
      vid->session_buffer = si_vid_create_buffer(vid->screen, PIPE_USAGE_DEFAULT,
                                                 PIPE_RESOURCE_FLAG_UNMAPPABLE, vid->caps->session_size);
      if (!vid->session_buffer) {
         ERROR("Failed to allocate sw ctx buffer");
         return MMLIB_STATUS_OUT_OF_MEM;
      }
   }

   if (vid->enc->metadata_size) {
      vid->metadata_buffer = si_vid_create_buffer(vid->screen, PIPE_USAGE_DEFAULT,
                                                  PIPE_RESOURCE_FLAG_UNMAPPABLE, vid->enc->metadata_size);
      if (!vid->metadata_buffer) {
         ERROR("Failed to allocate metadata buffer");
         return MMLIB_STATUS_OUT_OF_MEM;
      }
   }

   if (vid->enc->context_size) {
      vid->ctx_buffer = si_vid_create_buffer(vid->screen, PIPE_USAGE_DEFAULT,
                                             PIPE_RESOURCE_FLAG_UNMAPPABLE, vid->enc->context_size);
      if (!vid->ctx_buffer) {
         ERROR("Failed to allocate context buffer");
         return MMLIB_STATUS_OUT_OF_MEM;
      }
   }

   if (vid->enc->param.codec == AC_VIDEO_CODEC_AV1) {
      vid->cdf_buffer = si_vid_create_buffer(vid->screen, PIPE_USAGE_DEFAULT, 0, vid->enc->av1_cdf_table_size);
      if (!vid->cdf_buffer) {
         ERROR("Failed to allocate cdf buffer");
         return MMLIB_STATUS_OUT_OF_MEM;
      }

      void *ptr = vid->ws->buffer_map(vid->ws, vid->cdf_buffer->buf, NULL, PIPE_MAP_READ_WRITE | RADEON_MAP_TEMPORARY);
      vid->enc->init_av1_cdf_table_buf(vid->enc, ptr);
      vid->ws->buffer_unmap(vid->ws, vid->cdf_buffer->buf);
   }

   return status;
}

static int si_enc_destroy_encoder(struct si_video_enc *vid)
{
   /* No destroy cmd needed */
   if (vid->enc->max_destroy_cmd_dw == 0)
      return 0;

   struct ac_video_enc_destroy_cmd cmd = {
      .cmd_buffer = vid->cs.current.buf + vid->cs.current.cdw,
      .session_va =  si_enc_buf_address(vid, vid->session_buffer, RADEON_USAGE_READWRITE, RADEON_DOMAIN_GTT),
   };

   int ret = vid->enc->build_destroy_cmd(vid->enc, &cmd);

   if (ret == 0) {
      vid->cs.current.cdw += cmd.out.cmd_dw;
      si_enc_flush(vid, 0, NULL);
   }

   return ret;
}

static void si_enc_destroy(struct pipe_video_codec *encoder)
{
   struct si_video_enc *vid = (struct si_video_enc *)encoder;

   if (vid->enc) {
      si_enc_destroy_encoder(vid);
      vid->enc->destroy(vid->enc);
      vid->ws->cs_destroy(&vid->cs);
   }

   if (vid->ectx)
      vid->ectx->destroy(vid->ectx);

   si_resource_reference(&vid->ctx_buffer, NULL);
   si_resource_reference(&vid->session_buffer, NULL);
   si_resource_reference(&vid->metadata_buffer, NULL);
   si_resource_reference(&vid->cdf_buffer, NULL);
   si_resource_reference(&vid->qp_map, NULL);

   for (unsigned i = 0; i < ARRAY_SIZE(vid->dpb); i++) {
      si_resource_reference(&vid->dpb[i], NULL);
      si_resource_reference(&vid->pre_dpb[i], NULL);
   }

   FREE(vid);
}

static bool encode_cmd_update_rc(struct si_video_enc *vid,
                                 unsigned temporal_layer_index,
                                 mmlib_enc_rate_quality_control_layer_param *layer_param,
                                 mmlib_enc_rate_quality_control_picture_param *picture_param)
{
   bool changed = false;

   mmlib_enc_rate_quality_control_layer_param *rc_layer_param = &vid->rc_layer_param[temporal_layer_index];
   if (memcmp(rc_layer_param, layer_param, sizeof(*rc_layer_param))) {
      memcpy(rc_layer_param, layer_param, sizeof(*rc_layer_param));
      changed = true;
   }

   mmlib_enc_rate_quality_control_picture_param *rc_picture_param = &vid->rc_picture_param[temporal_layer_index];
   if (memcmp(rc_picture_param, picture_param, sizeof(*rc_picture_param))) {
      memcpy(rc_picture_param, picture_param, sizeof(*rc_picture_param));
      changed = true;
   }

   return changed;
}

static mmlib_status encode_cmd_setup_dpb(struct si_video_enc *vid, unsigned dpb_size, uint8_t cur_idx)
{
   struct si_screen *sscreen = (struct si_screen *)vid->screen;
   mmlib_status status = MMLIB_STATUS_OK;

   if (!vid->caps->separate_refs) {
      if (dpb_size > vid->dpb_size) {
         vid->dpb_size = dpb_size;

         struct ac_video_enc_session_param param = vid->enc->param;
         param.max_num_ref = vid->dpb_size;
         uint32_t ctx_size = ac_video_enc_dpb_size(sscreen->mmlib, &sscreen->info, &param);

         if (!vid->ctx_buffer) {
            vid->ctx_buffer = si_vid_create_buffer(vid->screen, PIPE_USAGE_DEFAULT,
                                                   PIPE_RESOURCE_FLAG_UNMAPPABLE, ctx_size);
            if (!vid->ctx_buffer) {
               ERROR("Failed to create context buffer");
               return MMLIB_STATUS_OUT_OF_MEM;
            }
         } else if (!si_vid_resize_buffer(vid->base.context, &vid->ctx_buffer, ctx_size)) {
            ERROR("Failed to resize context buffer");
            return MMLIB_STATUS_OUT_OF_MEM;
         }
      }
   } else if (!vid->dpb[cur_idx]) {
      struct ac_video_enc_session_param param = vid->enc->param;
      param.max_num_ref = 1;
      uint32_t dpb_size = ac_video_enc_dpb_size(sscreen->mmlib, &sscreen->info, &param);
      vid->dpb[cur_idx] = si_vid_create_buffer(vid->screen, PIPE_USAGE_DEFAULT,
                                               PIPE_RESOURCE_FLAG_UNMAPPABLE, dpb_size);
      if (!vid->dpb[cur_idx]) {
         ERROR("Failed to create dpb buffer");
         return MMLIB_STATUS_OUT_OF_MEM;
      }

      if (vid->enc->param.preencode) {
         /* MMLIB: This should be smaller (need another size query) */
         vid->pre_dpb[cur_idx] = si_vid_create_buffer(vid->screen, PIPE_USAGE_DEFAULT,
                                                      PIPE_RESOURCE_FLAG_UNMAPPABLE, dpb_size);
         if (!vid->pre_dpb[cur_idx]) {
            ERROR("Failed to create dpb buffer");
            return MMLIB_STATUS_OUT_OF_MEM;
         }
      }
   }

   return status;
}

static mmlib_status encode_cmd_qp_map(struct si_video_enc *vid, uint32_t aligned_width,
                                      uint32_t aligned_height, struct pipe_enc_roi *roi,
                                      struct ac_video_enc_encode_cmd *cmd)
{
   uint32_t width_block = DIV_ROUND_UP(aligned_width, vid->caps->qp_map_texel_size);
   uint32_t height_block = DIV_ROUND_UP(aligned_height, vid->caps->qp_map_texel_size);
   enum pipe_format format;

   if (vid->caps->qp_map_formats.r16_sint)
      format = PIPE_FORMAT_R16_SINT;
   else if (vid->caps->qp_map_formats.r32_sint)
      format = PIPE_FORMAT_R32_SINT;
   else
      return MMLIB_STATUS_UNSUPPORTED;

   vid->qp_map = si_resource(vid->screen->resource_create(vid->screen, &(struct pipe_resource){
      .format = format,
      .target = PIPE_TEXTURE_2D_ARRAY,
      .width0 = width_block,
      .height0 = height_block,
      .depth0 = 1,
      .array_size = 1,
      .usage = PIPE_USAGE_STAGING,
      .bind = PIPE_BIND_LINEAR,
   }));
   if (!vid->qp_map)
      return MMLIB_STATUS_OUT_OF_MEM;

   void *map = vid->ws->buffer_map(vid->ws, vid->qp_map->buf, NULL, PIPE_MAP_WRITE | RADEON_MAP_TEMPORARY);
   if (!map) {
      si_resource_reference(&vid->qp_map, NULL);
      return MMLIB_STATUS_FAIL;
   }

   memset(map, 0, vid->qp_map->buf->size);

   /* reverse the map sequence */
   for (int i = roi->num - 1; i >= 0; i--) {
      struct pipe_enc_region_in_roi *region = &roi->region[i];
      int32_t qp_value = region->qp_value;

      if (!region->valid)
         continue;

      if (vid->enc->param.codec == AC_VIDEO_CODEC_AV1 &&
          vid->caps->av1.qp_map_rc_div5 &&
          cmd->rc_method != MMLIB_ENC_RATE_CONTROL_METHOD_NONE) {
         /* mapped av1 qi into the legacy qp range by dividing by 5 and
          * rounding up in any rate control mode.
          */
         if (region->qp_value > 0)
            qp_value = (region->qp_value + 2) / 5;
         else if (region->qp_value < 0)
            qp_value = (region->qp_value - 2) / 5;
      }

      uint32_t region_x = DIV_ROUND_UP(region->x, vid->caps->qp_map_texel_size);
      uint32_t region_y = DIV_ROUND_UP(region->y, vid->caps->qp_map_texel_size);
      uint32_t region_w = DIV_ROUND_UP(region->width, vid->caps->qp_map_texel_size);
      uint32_t region_h = DIV_ROUND_UP(region->height, vid->caps->qp_map_texel_size);
      uint32_t pitch = ((struct si_texture *)vid->qp_map)->surface.u.gfx9.surf_pitch;

      for (unsigned j = region_x; j < MIN2(region_x + region_w, width_block); j++) {
         for (unsigned k = region_y; k < MIN2(region_y + region_h, height_block); k++) {
            if (vid->caps->qp_map_formats.r16_sint)
               ((int16_t *)map)[j + k * pitch] = qp_value;
            else if (vid->caps->qp_map_formats.r32_sint)
               ((int32_t *)map)[j + k * pitch] = qp_value;
         }
      }
   }

   vid->ws->buffer_unmap(vid->ws, vid->qp_map->buf);

   si_enc_fill_surface(vid, &vid->qp_map->b.b, format, RADEON_USAGE_READ, &cmd->qp_map_surface);

   return MMLIB_STATUS_OK;
}

static mmlib_status encode_cmd_build(struct si_video_enc *vid, struct pipe_video_buffer *target,
                                    unsigned bs_offset, struct ac_video_enc_encode_cmd *cmd)
{
   mmlib_status status;

   si_enc_fill_surface(vid, ((struct vl_video_buffer *)target)->resources[0], target->buffer_format,
                       RADEON_USAGE_READ, &cmd->encode_surface);
   cmd->session_va = si_enc_buf_address(vid, vid->session_buffer, RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
   cmd->context_va = si_enc_buf_address(vid, vid->ctx_buffer, RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
   cmd->metadata_va = si_enc_buf_address(vid, vid->metadata_buffer, RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
   cmd->feedback_va = si_enc_buf_address(vid, vid->fb->res, RADEON_USAGE_WRITE, RADEON_DOMAIN_VRAM);
   cmd->statistics_va = vid->caps->feedback.avg_qp ? cmd->feedback_va + vid->caps->feedback_size : 0;
   cmd->av1_cdf_table_va = si_enc_buf_address(vid, vid->cdf_buffer, RADEON_USAGE_WRITE, RADEON_DOMAIN_VRAM);
   cmd->bitstream_va = si_enc_buf_address(vid, vid->bs_buffer, RADEON_USAGE_WRITE, RADEON_DOMAIN_GTT) + bs_offset;
   cmd->bitstream_size = vid->bs_buffer->b.b.width0 - bs_offset;
   cmd->num_refs = vid->dpb_size;
   cmd->cmd_buffer = vid->cs.current.buf + vid->cs.current.cdw;
   cmd->dpb_width = vid->base.width;
   cmd->dpb_height = vid->base.height;

   vid->fb->buffer_size = cmd->bitstream_size;

   if (vid->enc->query_encode_cmd_scratch) {
      struct ac_video_enc_scratch scratch = {
         .cmd = cmd,
      };
      vid->enc->query_encode_cmd_scratch(vid->enc, &scratch);
      if (scratch.out.scratch_size) {
         struct si_resource *buf = si_vid_create_buffer(vid->screen, PIPE_USAGE_DEFAULT,
                                                        PIPE_RESOURCE_FLAG_UNMAPPABLE,
                                                        scratch.out.scratch_size);
         if (!buf)
            return MMLIB_STATUS_OUT_OF_MEM;

         cmd->scratch_va = si_enc_buf_address(vid, buf, RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
         si_resource_reference(&buf, NULL);
      }
   }

   status = vid->enc->build_encode_cmd(vid->enc, cmd);
   if (status != MMLIB_STATUS_OK) {
      ERROR("Failed to build encode command: %x", status);
      return status;
   }

   vid->cs.current.cdw += cmd->out.cmd_dw;
   return status;
}

static mmlib_status si_enc_h264(struct si_video_enc *vid, struct pipe_video_buffer *target)
{
   struct si_screen *sscreen = (struct si_screen *)vid->screen;
   struct pipe_h264_enc_picture_desc *pic = vid->avc.desc;
   mmlib_status status;

   uint32_t num_temporal_layers = MAX2(1, pic->seq.num_temporal_layers);

   mmlib_enc_avc_encode_param encode_param = {
      .task_id = vid->task_id++,
      .initialize = !vid->enc,
      .picture_type = avc_picture_type(pic->picture_type),
      .speed_quality_preset = pic->quality_modes.preset_mode + 1,
      .encode_latency = sscreen->multimedia_debug_flags & DBG(LOW_LATENCY_ENCODE) ? 1000 : 0,
      .max_num_temporal_layers = num_temporal_layers,
      .motion_estimation_precision = MMLIB_ENC_MOTION_ESTIMATION_PRECISION_QUARTER,
      .max_num_slice_outputs = 1,
   };

   if (!vid->enc) {
      struct ac_video_enc_session_param param = {
         .codec = AC_VIDEO_CODEC_AVC,
         .sub_sample = AC_VIDEO_SUBSAMPLE_420,
         .max_width = vid->base.width,
         .max_height = vid->base.height,
         .max_bit_depth = 8,
         .max_num_temporal_layers = num_temporal_layers,
         .preencode = vid->caps->preencode && pic->quality_modes.pre_encode_mode,
      };

      status = si_enc_init_encoder(vid, &param);
      if (status != MMLIB_STATUS_OK) {
         ERROR("Failed to create h264 encoder");
         return status;
      }
   }

   vid->avc.sps_param = (mmlib_enc_avc_sps_param){
      .profile = enc_profile(vid->base.profile),
      .level = pic->seq.level_idc,
      .chroma_subsampling = (mmlib_video_subsample)vid->enc->param.sub_sample,
      .bit_depth = 8,
      .log2_max_frame_num_minus4 = pic->seq.log2_max_frame_num_minus4,
      .pic_order_cnt_type = pic->seq.pic_order_cnt_type,
      .log2_max_pic_order_cnt_lsb_minus4 = pic->seq.log2_max_pic_order_cnt_lsb_minus4,
      .pic_width_in_mbs_minus1 = pic->seq.pic_width_in_mbs_minus1,
      .pic_height_in_map_units_minus1 = pic->seq.pic_height_in_map_units_minus1,
      .frame_mbs_only_flag = true,
      .direct8x8_inference_flag = true,
      .frame_cropping_flag = pic->seq.enc_frame_cropping_flag,
      .frame_crop_left_offset = pic->seq.enc_frame_crop_left_offset,
      .frame_crop_right_offset = pic->seq.enc_frame_crop_right_offset,
      .frame_crop_top_offset = pic->seq.enc_frame_crop_top_offset,
      .frame_crop_bottom_offset = pic->seq.enc_frame_crop_bottom_offset,
   };

   vid->avc.pps_param = (mmlib_enc_avc_pps_param){
      .cabac_enable = pic->pic_ctrl.enc_cabac_enable,
      .chroma_qp_index_offset = pic->pic_ctrl.chroma_qp_index_offset,
      .deblocking_filter_control_present_flag = pic->pic_ctrl.deblocking_filter_control_present_flag,
      .constrained_intra_pred_flag = pic->pic_ctrl.constrained_intra_pred_flag,
      .second_chroma_qp_index_offset = pic->pic_ctrl.second_chroma_qp_index_offset,
   };

   if (vid->caps->avc.chroma_qp_index_offset_0)
      vid->avc.pps_param.chroma_qp_index_offset = 0;

   if (vid->caps->avc.deblocking_filter_control_present_flag_1)
      vid->avc.pps_param.deblocking_filter_control_present_flag = 1;

   if (vid->caps->avc.transform_8x8 && pic->pic_ctrl.transform_8x8_mode_flag &&
       (!vid->caps->avc.transform_8x8_needs_cabac || pic->pic_ctrl.enc_cabac_enable))
      vid->avc.pps_param.transform_8x8_mode_flag = true;

   if (pic->pic_ctrl.weighted_bipred_idc == 2)
      vid->avc.pps_param.weighted_bi_pred_mode = MMLIB_ENC_AVC_WEIGHTED_BI_PRED_MODE_IMPLICIT;
   else
      vid->avc.pps_param.weighted_bi_pred_mode = MMLIB_ENC_AVC_WEIGHTED_BI_PRED_MODE_DEFAULT;

   /* Slice Control */
   uint32_t num_mbs_total = DIV_ROUND_UP(vid->base.width, 16) * DIV_ROUND_UP(vid->base.height, 16);
   if (pic->num_slice_descriptors <= 1) {
      encode_param.slice_size = num_mbs_total;
   } else {
      bool use_app_config = true;
      encode_param.slice_size = pic->slices_descriptors[0].num_macroblocks;

      /* All slices must have equal size */
      for (unsigned i = 1; i < pic->num_slice_descriptors - 1; i++) {
         if (encode_param.slice_size != pic->slices_descriptors[i].num_macroblocks)
            use_app_config = false;
      }
      /* Except last one can be smaller */
      if (pic->slices_descriptors[pic->num_slice_descriptors - 1].num_macroblocks > encode_param.slice_size)
         use_app_config = false;

      if (!use_app_config) {
         assert(num_mbs_total >= pic->num_slice_descriptors);
         encode_param.slice_size = (num_mbs_total + pic->num_slice_descriptors - 1) / pic->num_slice_descriptors;
      }
   }
   encode_param.slice_control_mode = MMLIB_ENC_AVC_SLICE_CONTROL_MODE_FIXED_MB;
   if (vid->caps->avc.variable_slice_control) {
      uint32_t mbs_total = 0;
      encode_param.num_slices = MIN2(pic->num_slice_descriptors, MMLIB_ENC_MAX_NUM_SLICES);
      for (unsigned i = 0; i < encode_param.num_slices; i++) {
         encode_param.slice_sizes_array[i] = pic->slices_descriptors[i].num_macroblocks;
         mbs_total += pic->slices_descriptors[i].num_macroblocks;
      }
      if (mbs_total != num_mbs_total) {
         encode_param.num_slices = MIN2(encode_param.num_slices, num_mbs_total);
         for (unsigned i = 0; i < encode_param.num_slices; i++) {
            uint32_t slice_size = num_mbs_total / encode_param.num_slices;
            if (i == encode_param.num_slices - 1)
               slice_size = num_mbs_total - (slice_size * i);
            encode_param.slice_sizes_array[i] = slice_size;
         }
      }
      encode_param.slice_control_mode = MMLIB_ENC_AVC_SLICE_CONTROL_MODE_VARIABLE_MB;
   }

   /* Rate Control */
   bool update_rc = encode_param.initialize;
   mmlib_enc_rate_quality_control_layer_param *rc_layer_params[4];
   mmlib_enc_rate_quality_control_picture_param *rc_picture_params[4];

   mmlib_enc_rate_quality_control_session_param rc_session_param = {
      .rate_control_method = rate_control_method(pic->rate_ctrl[0].rate_ctrl_method),
      .initial_buffer_fullness = pic->rate_ctrl[0].vbv_buf_lv,
      .vbaq_mode = pic->quality_modes.vbaq_mode ? MMLIB_ENC_VBAQ_MODE_AUTO : MMLIB_ENC_VBAQ_MODE_NONE,
   };

   mmlib_enc_rate_quality_control_config rc_config = {
      .p_session_param = &rc_session_param,
      .num_temporal_layers = num_temporal_layers,
      .num_layer_configurations = num_temporal_layers,
      .pp_layer_param = rc_layer_params,
      .num_picture_configurations = num_temporal_layers,
      .pp_picture_param = rc_picture_params,
   };

   for (unsigned i = 0; i < num_temporal_layers; i++) {
      mmlib_enc_rate_quality_control_layer_param rc_layer_param = {
         .temporal_layer_index = i,
         .target_bit_rate = pic->rate_ctrl[i].target_bitrate,
         .peak_bit_rate = pic->rate_ctrl[i].peak_bitrate,
         .frame_rate_numerator = pic->rate_ctrl[i].frame_rate_num,
         .frame_rate_denominator = pic->rate_ctrl[i].frame_rate_den,
         .vbv_buffer_size = pic->rate_ctrl[i].vbv_buffer_size,
      };
      if (!rc_layer_param.frame_rate_numerator || !rc_layer_param.frame_rate_denominator) {
         rc_layer_param.frame_rate_numerator = 30;
         rc_layer_param.frame_rate_denominator = 1;
      }
      rc_config.pp_layer_param[i] = &vid->rc_layer_param[i];

      mmlib_enc_rate_quality_control_picture_param rc_picture_param = {
         .temporal_layer_index = i,
         .max_au_size_i = pic->rate_ctrl[0].max_au_size,
         .max_au_size_p = pic->rate_ctrl[0].max_au_size,
         .max_au_size_b = pic->rate_ctrl[0].max_au_size,
         .qp_i = pic->quant_i_frames,
         .qp_p = pic->quant_p_frames,
         .qp_b = pic->quant_b_frames,
         .max_qp_i = pic->rate_ctrl[0].max_qp ? pic->rate_ctrl[0].max_qp : 51,
         .min_qp_i = pic->rate_ctrl[0].min_qp,
         .max_qp_p = pic->rate_ctrl[0].max_qp ? pic->rate_ctrl[0].max_qp : 51,
         .min_qp_p = pic->rate_ctrl[0].min_qp,
         .max_qp_b = pic->rate_ctrl[0].max_qp ? pic->rate_ctrl[0].max_qp : 51,
         .min_qp_b = pic->rate_ctrl[0].min_qp,
         .enable_filler_data =
            rc_session_param.rate_control_method == MMLIB_ENC_RATE_CONTROL_METHOD_CBR &&
            pic->rate_ctrl[0].fill_data_enable,
         .skip_frame_enable = pic->rate_ctrl[0].skip_frame_enable,
         .enforce_hrd = pic->rate_ctrl[0].enforce_hrd,
         .qvbr_quality_level = pic->rate_ctrl[0].vbr_quality_factor,
      };
      rc_config.pp_picture_param[i] = &vid->rc_picture_param[i];

      update_rc |= encode_cmd_update_rc(vid, i, &rc_layer_param, &rc_picture_param);
   }

   if (update_rc)
      encode_param.p_rate_quality_control_config = &rc_config;

   /* Intra Refresh */
   encode_param.intra_refresh_mode = pic->intra_refresh.mode;
   encode_param.intra_refresh_offset = pic->intra_refresh.offset;
   encode_param.intra_refresh_size = pic->intra_refresh.region_size;

   /* Slice Header */
   mmlib_enc_avc_slice_header_param slice_header_param = {
      .temporal_id = pic->pic_ctrl.temporal_id,
      .is_reference_flag = !pic->not_referenced,
      .cabac_init_idc = pic->pic_ctrl.enc_cabac_init_idc,
      .disable_deblocking_filter_idc = pic->slice.disable_deblocking_filter_idc,
      .slice_alpha_c0_offset_div2 = pic->slice.slice_alpha_c0_offset_div2,
      .slice_beta_offset_div2 = pic->slice.slice_beta_offset_div2,
      .frame_num = pic->slice.frame_num,
      .idr_pic_id = pic->slice.idr_pic_id,
      .picture_order_count = pic->pic_order_cnt,
      .delta_pic_order_cnt0 = pic->slice.delta_pic_order_cnt0,
      .redundant_pic_cnt = pic->slice.redundant_pic_cnt,
      .num_ref_idx_active_override_flag = pic->slice.num_ref_idx_active_override_flag,
      .num_ref_idx_l0_active_minus1 = pic->slice.num_ref_idx_active_override_flag ?
         pic->slice.num_ref_idx_l0_active_minus1 : pic->pic_ctrl.num_ref_idx_l0_default_active_minus1,
      .num_ref_idx_l1_active_minus1 = pic->slice.num_ref_idx_active_override_flag ?
         pic->slice.num_ref_idx_l1_active_minus1 : pic->pic_ctrl.num_ref_idx_l1_default_active_minus1,
      .no_output_of_prior_pics_flag = pic->slice.no_output_of_prior_pics_flag,
      .long_term_reference_flag = pic->slice.long_term_reference_flag,
      .direct_spatial_mv_pred_flag = pic->slice.direct_spatial_mv_pred_flag,
   };

   for (uint8_t i = 0; i < pic->slice.num_ref_list0_mod_operations; i++) {
      struct pipe_h264_ref_list_mod_entry *entry = &pic->slice.ref_list0_mod_operations[i];
      slice_header_param.ref_list0_mod_operations[i].operation = (entry->modification_of_pic_nums_idc + 1) % 4;
      slice_header_param.ref_list0_mod_operations[i].abs_diff_pic_num_minus1 = entry->abs_diff_pic_num_minus1;
      slice_header_param.ref_list0_mod_operations[i].long_term_pic_num = entry->long_term_pic_num;
   }
   slice_header_param.ref_list0_mod_operations[pic->slice.num_ref_list0_mod_operations].operation = MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_END;

   for (uint8_t i = 0; i < pic->slice.num_ref_list1_mod_operations; i++) {
      struct pipe_h264_ref_list_mod_entry *entry = &pic->slice.ref_list1_mod_operations[i];
      slice_header_param.ref_list1_mod_operations[i].operation = (entry->modification_of_pic_nums_idc + 1) % 4;
      slice_header_param.ref_list1_mod_operations[i].abs_diff_pic_num_minus1 = entry->abs_diff_pic_num_minus1;
      slice_header_param.ref_list1_mod_operations[i].long_term_pic_num = entry->long_term_pic_num;
   }
   slice_header_param.ref_list1_mod_operations[pic->slice.num_ref_list1_mod_operations].operation = MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_END;

   for (uint8_t i = 0; i < pic->slice.num_ref_pic_marking_operations; i++) {
      struct pipe_h264_ref_pic_marking_entry *entry = &pic->slice.ref_pic_marking_operations[i];
      slice_header_param.ref_pic_marking_operations[i].operation = entry->memory_management_control_operation;
      slice_header_param.ref_pic_marking_operations[i].difference_of_pic_nums_minus1 = entry->difference_of_pic_nums_minus1;
      slice_header_param.ref_pic_marking_operations[i].long_term_pic_num = entry->long_term_pic_num;
      slice_header_param.ref_pic_marking_operations[i].long_term_frame_idx = entry->long_term_frame_idx;
      slice_header_param.ref_pic_marking_operations[i].max_long_term_frame_idx_plus1 = entry->max_long_term_frame_idx_plus1;
   }
   slice_header_param.ref_pic_marking_operations[pic->slice.num_ref_pic_marking_operations].operation = MMLIB_ENC_AVC_REF_PIC_MARKING_OP_END;

   if (encode_param.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B && vid->caps->avc.b_l0_refs <= slice_header_param.num_ref_idx_l0_active_minus1) {
      slice_header_param.num_ref_idx_active_override_flag = true;
      slice_header_param.num_ref_idx_l0_active_minus1 = vid->caps->avc.b_l0_refs - 1;
      slice_header_param.ref_list0_mod_operations[slice_header_param.num_ref_idx_l0_active_minus1 + 1].operation = MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_END;
   }

   struct ac_video_enc_encode_cmd cmd = {
      .rc_method = rate_control_method(pic->rate_ctrl[0].rate_ctrl_method),
      .gop_size = pic->gop_size,
      .gop_i_remain = pic->i_remain,
      .gop_p_remain = pic->p_remain,
      .codec_param.avc = {
         .p_encode_param = &encode_param,
         .p_slice_header_param = &slice_header_param,
         .p_sps_param = &vid->avc.sps_param,
         .p_pps_param = &vid->avc.pps_param,
      },
   };

   uint32_t max_padding_width = vid->caps->width_alignment - 2;
   uint32_t max_padding_height = vid->caps->height_alignment - 2;
   uint32_t aligned_width = align(vid->base.width, vid->caps->width_alignment);
   uint32_t aligned_height = align(vid->base.height, vid->caps->height_alignment);

   if (aligned_width > target->width)
      cmd.padding_width = aligned_width - target->width;
   if (aligned_height > target->height)
      cmd.padding_height = aligned_height - target->height;

   /* Input surface can be smaller if the difference is within padding bounds. */
   if (cmd.padding_width > max_padding_width || cmd.padding_height > max_padding_height)
      ERROR("Input surface size doesn't match aligned size\n");

   if (pic->seq.enc_frame_cropping_flag) {
      uint32_t pad_w = (pic->seq.enc_frame_crop_left_offset + pic->seq.enc_frame_crop_right_offset) * 2;
      uint32_t pad_h = (pic->seq.enc_frame_crop_top_offset + pic->seq.enc_frame_crop_bottom_offset) * 2;
      cmd.padding_width = CLAMP(pad_w, cmd.padding_width, max_padding_width);
      cmd.padding_height = CLAMP(pad_h, cmd.padding_height, max_padding_height);
   }

   encode_param.picture_width = aligned_width - cmd.padding_width;
   encode_param.picture_height = aligned_height - cmd.padding_height;
   encode_param.pic_width_in_mbs_minus1 = DIV_ROUND_UP(aligned_width, 16) - 1;
   encode_param.pic_height_in_map_units_minus1 = DIV_ROUND_UP(aligned_height, 16) - 1;

   /* QP Map */
   if (pic->roi.num) {
      status = encode_cmd_qp_map(vid, aligned_width, aligned_height, &pic->roi, &cmd);
      if (status == MMLIB_STATUS_OK)
         encode_param.qp_map_type = MMLIB_ENC_QP_MAP_TYPE_DELTA;
   }

   /* EFC */
   if (vid->efc_param.color_format_conversion_formats != MMLIB_ENC_COLOR_FORMAT_CONVERSION_NONE)
      encode_param.p_color_format_conversion_param = &vid->efc_param;

   /* References */
   mmlib_enc_avc_reference_picture_info *l0_refs[ARRAY_SIZE(vid->avc.l0_refs)];
   mmlib_enc_avc_reference_picture_info *l1_refs[ARRAY_SIZE(vid->avc.l1_refs)];

   encode_param.pp_list0_reference_pictures = l0_refs;
   encode_param.pp_list1_reference_pictures = l1_refs;
   encode_param.num_list0_reference_pictures = count_ref_frames(pic->ref_list0, ARRAY_SIZE(pic->ref_list0));
   encode_param.num_list1_reference_pictures = count_ref_frames(pic->ref_list1, ARRAY_SIZE(pic->ref_list1));

   if (encode_param.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B)
      encode_param.num_list0_reference_pictures = MIN2(vid->caps->avc.b_l0_refs, encode_param.num_list0_reference_pictures);

   for (uint32_t i = 0; i < encode_param.num_list0_reference_pictures; i++) {
      struct pipe_h264_enc_dpb_entry *ref = &pic->dpb[pic->ref_list0[i]];
      vid->avc.l0_refs[i].reference_picture_index = pic->ref_list0[i];
      vid->avc.l0_refs[i].picture_type = avc_picture_type(ref->picture_type);
      vid->avc.l0_refs[i].is_long_term = ref->is_ltr;
      vid->avc.l0_refs[i].frame_num = ref->frame_idx;
      vid->avc.l0_refs[i].picture_order_cnt = ref->pic_order_cnt;
      l0_refs[i] = &vid->avc.l0_refs[i];

      if (vid->caps->separate_refs) {
         cmd.ref0_va[i] = si_enc_buf_address(vid, vid->dpb[pic->ref_list0[i]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
         if (vid->enc->param.preencode)
            cmd.preencode.ref0_va[i] = si_enc_buf_address(vid, vid->pre_dpb[pic->ref_list0[i]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
      }
   }

   for (uint32_t i = 0; i < encode_param.num_list1_reference_pictures; i++) {
      struct pipe_h264_enc_dpb_entry *ref = &pic->dpb[pic->ref_list1[i]];
      vid->avc.l1_refs[i].reference_picture_index = pic->ref_list1[i];
      vid->avc.l1_refs[i].picture_type = avc_picture_type(ref->picture_type);
      vid->avc.l1_refs[i].is_long_term = ref->is_ltr;
      vid->avc.l1_refs[i].frame_num = ref->frame_idx;
      vid->avc.l1_refs[i].picture_order_cnt = ref->pic_order_cnt;
      l1_refs[i] = &vid->avc.l1_refs[i];

      if (vid->caps->separate_refs) {
         cmd.ref1_va[i] = si_enc_buf_address(vid, vid->dpb[pic->ref_list1[i]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
         if (vid->enc->param.preencode)
            cmd.preencode.ref1_va[i] = si_enc_buf_address(vid, vid->pre_dpb[pic->ref_list1[i]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
      }
   }

   /* Recon */
   status = encode_cmd_setup_dpb(vid, MAX2(pic->seq.max_num_ref_frames + 1, pic->dpb_size), pic->dpb_curr_pic);
   if (status != MMLIB_STATUS_OK)
      return status;

   if (!vid->caps->separate_refs) {
      encode_param.reconstructed_picture_index = pic->dpb_curr_pic;
   } else {
      cmd.recon_va = si_enc_buf_address(vid, vid->dpb[pic->dpb_curr_pic], RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
      if (vid->enc->param.preencode)
         cmd.preencode.recon_va = si_enc_buf_address(vid, vid->pre_dpb[pic->dpb_curr_pic], RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
   }

   unsigned bs_offset = 0;
   vid->fb->data = encode_cmd_get_headers(vid, &pic->raw_headers, &bs_offset);

   return encode_cmd_build(vid, target, bs_offset, &cmd);
}

static void copy_st_ref_pic_set(struct pipe_h265_st_ref_pic_set *rps, mmlib_enc_hevc_short_term_ref_pic_set *out)
{
   out->inter_ref_pic_set_prediction_flag = rps->inter_ref_pic_set_prediction_flag;
   out->delta_idx_minus1 = rps->delta_idx_minus1;
   out->delta_rps_sign = rps->delta_rps_sign;
   out->abs_delta_rps_minus1 = rps->abs_delta_rps_minus1;
   out->num_negative_pics = rps->num_negative_pics;
   out->num_positive_pics = rps->num_positive_pics;
   for (unsigned i = 0; i < 16; i++) {
      out->used_by_curr_pic_flag[i] = rps->used_by_curr_pic_flag[i];
      out->use_delta_flag[i] = rps->use_delta_flag[i];
      out->delta_poc_s0_minus1[i] = rps->delta_poc_s0_minus1[i];
      out->used_by_curr_pic_s0_flag[i] = rps->used_by_curr_pic_s0_flag[i];
      out->delta_poc_s1_minus1[i] = rps->delta_poc_s1_minus1[i];
      out->used_by_curr_pic_s1_flag[i] = rps->used_by_curr_pic_s1_flag[i];
   }
}

static mmlib_status si_enc_h265(struct si_video_enc *vid, struct pipe_video_buffer *target)
{
   struct si_screen *sscreen = (struct si_screen *)vid->screen;
   struct pipe_h265_enc_picture_desc *pic = vid->hevc.desc;
   mmlib_status status;

   uint32_t num_temporal_layers = MAX2(1, pic->seq.num_temporal_layers);

   mmlib_enc_hevc_encode_param encode_param = {
      .task_id = vid->task_id++,
      .initialize = !vid->enc,
      .picture_type = hevc_picture_type(pic->picture_type),
      .speed_quality_preset = pic->quality_modes.preset_mode + 1,
      .encode_latency = sscreen->multimedia_debug_flags & DBG(LOW_LATENCY_ENCODE) ? 1000 : 0,
      .max_num_temporal_layers = num_temporal_layers,
      .motion_estimation_precision = MMLIB_ENC_MOTION_ESTIMATION_PRECISION_QUARTER,
      .max_num_slice_outputs = 1,
   };

   if (!vid->enc) {
      struct ac_video_enc_session_param param = {
         .codec = AC_VIDEO_CODEC_HEVC,
         .sub_sample = AC_VIDEO_SUBSAMPLE_420,
         .max_width = vid->base.width,
         .max_height = vid->base.height,
         .max_bit_depth = pic->seq.bit_depth_chroma_minus8 + 8,
         .preencode = vid->caps->preencode && pic->quality_modes.pre_encode_mode,
         .max_num_temporal_layers = num_temporal_layers,
      };

      status = si_enc_init_encoder(vid, &param);
      if (status != MMLIB_STATUS_OK) {
         ERROR("Failed to create hevc encoder");
         return status;
      }
   }

   vid->hevc.sps_param = (mmlib_enc_hevc_sps_param){
      .profile = enc_profile(vid->base.profile),
      .level = pic->seq.general_level_idc,
      .tier = pic->seq.general_tier_flag,
      .chroma_subsampling = (mmlib_video_subsample)vid->enc->param.sub_sample,
      .pic_width_in_luma_samples = align(vid->base.width, vid->caps->width_alignment),
      .pic_height_in_luma_samples = align(vid->base.height, vid->caps->height_alignment),
      .conf_win_left_offset = pic->seq.conf_win_left_offset,
      .conf_win_right_offset = pic->seq.conf_win_right_offset,
      .conf_win_top_offset = pic->seq.conf_win_top_offset,
      .conf_win_bottom_offset = pic->seq.conf_win_bottom_offset,
      .bit_depth = pic->seq.bit_depth_chroma_minus8 + 8,
      .log2_max_pic_order_cnt_lsb_minus4 = pic->seq.log2_max_pic_order_cnt_lsb_minus4,
      .log2_min_luma_coding_block_size_minus3 = vid->caps->hevc.log2_min_luma_coding_block_size_minus3,
      .log2_diff_max_min_luma_coding_block_size = vid->caps->hevc.log2_diff_max_min_luma_coding_block_size,
      .log2_min_luma_transform_block_size_minus2 = vid->caps->hevc.log2_min_luma_transform_block_size_minus2,
      .log2_diff_max_min_luma_transform_block_size = vid->caps->hevc.log2_diff_max_min_luma_transform_block_size,
      .max_transform_hierarchy_depth_inter = vid->caps->hevc.log2_diff_max_min_luma_coding_block_size + 1,
      .max_transform_hierarchy_depth_intra = vid->caps->hevc.log2_diff_max_min_luma_coding_block_size + 1,
      .amp_enabled_flag = pic->seq.amp_enabled_flag,
      .num_short_term_ref_pic_sets = pic->seq.num_short_term_ref_pic_sets,
      .long_term_ref_pics_present_flag = pic->seq.long_term_ref_pics_present_flag,
      .num_long_term_ref_pics_sps = pic->seq.num_long_term_ref_pics_sps,
      .strong_intra_smoothing_enabled_flag = pic->seq.strong_intra_smoothing_enabled_flag,
   };

   for (unsigned i = 0; i < pic->seq.num_short_term_ref_pic_sets; i++)
      copy_st_ref_pic_set(&pic->seq.st_ref_pic_set[i], &vid->hevc.sps_param.short_term_ref_pic_set[i]);

   if (vid->caps->hevc.sao)
      vid->hevc.sps_param.sample_adaptive_offset_enabled_flag = pic->seq.sample_adaptive_offset_enabled_flag;

   if (vid->caps->hevc.pcm)
      vid->hevc.sps_param.pcm_enabled_flag = pic->seq.pcm_enabled_flag;

   if (vid->caps->hevc.temporal_mvp)
      vid->hevc.sps_param.sps_temporal_mvp_enabled_flag = pic->seq.sps_temporal_mvp_enabled_flag;

   vid->hevc.pps_param = (mmlib_enc_hevc_pps_param){
      .dependent_slice_segments_enabled_flag = pic->pic.dependent_slice_segments_enabled_flag,
      .output_flag_present_flag = pic->pic.output_flag_present_flag,
      .num_extra_slice_header_bits = pic->pic.num_extra_slice_header_bits,
      .cabac_init_present_flag = pic->pic.cabac_init_present_flag,
      .num_ref_idx_l0_default_active_minus1 = pic->pic.num_ref_idx_l0_default_active_minus1,
      .num_ref_idx_l1_default_active_minus1 = pic->pic.num_ref_idx_l1_default_active_minus1,
      .constrained_intra_pred_flag = pic->pic.constrained_intra_pred_flag,
      .cu_qp_delta_enabled_flag = 1,
      .diff_cu_qp_delta_depth = pic->pic.diff_cu_qp_delta_depth,
      .pps_cb_qp_offset = pic->pic.pps_cb_qp_offset,
      .pps_cr_qp_offset = pic->pic.pps_cr_qp_offset,
      .pps_slice_chroma_qp_offsets_present_flag = pic->pic.pps_slice_chroma_qp_offsets_present_flag,
      .transquant_bypass_enabled_flag = pic->pic.transquant_bypass_enabled_flag,
      .pps_loop_filter_across_slices_enabled_flag = pic->pic.pps_loop_filter_across_slices_enabled_flag,
      .deblocking_filter_control_present_flag = pic->pic.deblocking_filter_control_present_flag,
      .deblocking_filter_override_enabled_flag = pic->pic.deblocking_filter_override_enabled_flag,
      .pps_deblocking_filter_disabled_flag = pic->pic.pps_deblocking_filter_disabled_flag,
      .pps_beta_offset_div2 = pic->pic.pps_beta_offset_div2,
      .pps_tc_offset_div2 = pic->pic.pps_tc_offset_div2,
      .lists_modification_present_flag = pic->pic.lists_modification_present_flag,
      .log2_parallel_merge_level_minus2 = pic->pic.log2_parallel_merge_level_minus2,
   };

   if (vid->caps->hevc.transform_skip)
      vid->hevc.pps_param.transform_skip_enabled_flag = pic->pic.transform_skip_enabled_flag;

   /* Slice Control */
   uint32_t num_ctbs_total = DIV_ROUND_UP(vid->enc->param.max_width, 64) * DIV_ROUND_UP(vid->enc->param.max_height, 64);
   if (pic->num_slice_descriptors <= 1) {
      encode_param.slice_size = num_ctbs_total;
   } else {
      bool use_app_config = true;
      encode_param.slice_size = pic->slices_descriptors[0].num_ctu_in_slice;

      /* All slices must have equal size */
      for (unsigned i = 1; i < pic->num_slice_descriptors - 1; i++) {
         if (encode_param.slice_size != pic->slices_descriptors[i].num_ctu_in_slice)
            use_app_config = false;
      }
      /* Except last one can be smaller */
      if (pic->slices_descriptors[pic->num_slice_descriptors - 1].num_ctu_in_slice > encode_param.slice_size)
         use_app_config = false;

      if (!use_app_config) {
         assert(num_ctbs_total >= pic->num_slice_descriptors);
         encode_param.slice_size = (num_ctbs_total + pic->num_slice_descriptors - 1) / pic->num_slice_descriptors;
      }
   }
   encode_param.slice_control_mode = MMLIB_ENC_HEVC_SLICE_CONTROL_MODE_FIXED_CTB;
   encode_param.slice_segment_size = encode_param.slice_size;
   if (vid->caps->hevc.variable_slice_control) {
      uint32_t ctbs_total = 0;
      encode_param.num_slice_segments = MIN2(pic->num_slice_descriptors, MMLIB_ENC_MAX_NUM_SLICES);
      for (unsigned i = 0; i < encode_param.num_slice_segments; i++) {
         encode_param.slice_segment_info[i].num_ctbs_per_segment = pic->slices_descriptors[i].num_ctu_in_slice;
         encode_param.slice_segment_info[i].is_independent = 1;
         ctbs_total += pic->slices_descriptors[i].num_ctu_in_slice;
      }
      if (ctbs_total != num_ctbs_total) {
         encode_param.num_slice_segments = MIN2(encode_param.num_slice_segments, num_ctbs_total);
         for (unsigned i = 0; i < encode_param.num_slice_segments; i++) {
            uint32_t slice_size = num_ctbs_total / encode_param.num_slice_segments;
            if (i == encode_param.num_slice_segments - 1)
               slice_size = num_ctbs_total - (slice_size * i);
            encode_param.slice_segment_info[i].num_ctbs_per_segment = slice_size;
            encode_param.slice_segment_info[i].is_independent = 1;
         }
      }
      encode_param.slice_control_mode = MMLIB_ENC_HEVC_SLICE_CONTROL_MODE_VARIABLE_CTB;
   }

   /* Rate Control */
   bool update_rc = encode_param.initialize;
   mmlib_enc_rate_quality_control_layer_param *rc_layer_params[4];
   mmlib_enc_rate_quality_control_picture_param *rc_picture_params[4];

   mmlib_enc_rate_quality_control_session_param rc_session_param = {
      .rate_control_method = rate_control_method(pic->rc[0].rate_ctrl_method),
      .initial_buffer_fullness = pic->rc[0].vbv_buf_lv,
      .vbaq_mode = pic->quality_modes.vbaq_mode ? MMLIB_ENC_VBAQ_MODE_AUTO : MMLIB_ENC_VBAQ_MODE_NONE,
   };

   mmlib_enc_rate_quality_control_config rc_config = {
      .p_session_param = &rc_session_param,
      .num_temporal_layers = num_temporal_layers,
      .num_layer_configurations = num_temporal_layers,
      .pp_layer_param = rc_layer_params,
      .num_picture_configurations = num_temporal_layers,
      .pp_picture_param = rc_picture_params,
   };

   for (unsigned i = 0; i < num_temporal_layers; i++) {
      mmlib_enc_rate_quality_control_layer_param rc_layer_param = {
         .temporal_layer_index = i,
         .target_bit_rate = pic->rc[i].target_bitrate,
         .peak_bit_rate = pic->rc[i].peak_bitrate,
         .frame_rate_numerator = pic->rc[i].frame_rate_num,
         .frame_rate_denominator = pic->rc[i].frame_rate_den,
         .vbv_buffer_size = pic->rc[i].vbv_buffer_size,
      };
      if (!rc_layer_param.frame_rate_numerator || !rc_layer_param.frame_rate_denominator) {
         rc_layer_param.frame_rate_numerator = 30;
         rc_layer_param.frame_rate_denominator = 1;
      }
      rc_config.pp_layer_param[i] = &vid->rc_layer_param[i];

      mmlib_enc_rate_quality_control_picture_param rc_picture_param = {
         .temporal_layer_index = i,
         .max_au_size_i = pic->rc[0].max_au_size,
         .max_au_size_p = pic->rc[0].max_au_size,
         .max_au_size_b = pic->rc[0].max_au_size,
         .qp_i = pic->rc[0].quant_i_frames,
         .qp_p = pic->rc[0].quant_p_frames,
         .qp_b = pic->rc[0].quant_b_frames,
         .max_qp_i = pic->rc[0].max_qp ? pic->rc[0].max_qp : 51,
         .min_qp_i = pic->rc[0].min_qp,
         .max_qp_p = pic->rc[0].max_qp ? pic->rc[0].max_qp : 51,
         .min_qp_p = pic->rc[0].min_qp,
         .max_qp_b = pic->rc[0].max_qp ? pic->rc[0].max_qp : 51,
         .min_qp_b = pic->rc[0].min_qp,
         .enable_filler_data =
            rc_session_param.rate_control_method == MMLIB_ENC_RATE_CONTROL_METHOD_CBR &&
            pic->rc[0].fill_data_enable,
         .skip_frame_enable = pic->rc[0].skip_frame_enable,
         .enforce_hrd = pic->rc[0].enforce_hrd,
         .qvbr_quality_level = pic->rc[0].vbr_quality_factor,
      };
      rc_config.pp_picture_param[i] = &vid->rc_picture_param[i];

      update_rc |= encode_cmd_update_rc(vid, i, &rc_layer_param, &rc_picture_param);
   }

   if (update_rc)
      encode_param.p_rate_quality_control_config = &rc_config;

   /* Intra Refresh */
   encode_param.intra_refresh_mode = pic->intra_refresh.mode;
   encode_param.intra_refresh_offset = pic->intra_refresh.offset;
   encode_param.intra_refresh_size = pic->intra_refresh.region_size;

   /* Slice Header */
   mmlib_enc_hevc_short_term_ref_pic_set st_rps = {};
   mmlib_enc_hevc_slice_header_param slice_header_param = {
      .nal_type = pic->pic.nal_unit_type,
      .temporal_id = pic->pic.temporal_id,
      .no_output_of_prior_pics_flag = pic->slice.no_output_of_prior_pics_flag,
      .is_reference_flag = !pic->not_referenced,
      .discardable_flag = false,
      .pic_output_flag = pic->slice.pic_output_flag,
      .pic_order_cnt_val = pic->slice.slice_pic_order_cnt_lsb,
      .short_term_ref_pic_set_sps_flag = pic->slice.short_term_ref_pic_set_sps_flag,
      .short_term_ref_pic_set_idx = pic->slice.short_term_ref_pic_set_idx,
      .num_long_term_sps = pic->slice.num_long_term_sps,
      .num_long_term_pics = pic->slice.num_long_term_pics,
      .sao_disabled = !vid->hevc.sps_param.sample_adaptive_offset_enabled_flag || !pic->slice.slice_sao_luma_flag,
      .num_ref_idx_active_override_flag = pic->slice.num_ref_idx_active_override_flag,
      .num_ref_idx_l0_active_minus1 = pic->slice.num_ref_idx_active_override_flag ?
         pic->slice.num_ref_idx_l0_active_minus1 : pic->pic.num_ref_idx_l0_default_active_minus1,
      .num_ref_idx_l1_active_minus1 = pic->slice.num_ref_idx_active_override_flag ?
         pic->slice.num_ref_idx_l1_active_minus1 : pic->pic.num_ref_idx_l1_default_active_minus1,
      .ref_pic_list_modification_flag_l0 = pic->slice.ref_pic_lists_modification.ref_pic_list_modification_flag_l0,
      .ref_pic_list_modification_flag_l1 = pic->slice.ref_pic_lists_modification.ref_pic_list_modification_flag_l1,
      .cabac_init_flag = pic->slice.cabac_init_flag,
      .cb_qp_offset = pic->slice.slice_cb_qp_offset,
      .cr_qp_offset = pic->slice.slice_cr_qp_offset,
      .deblocking_filter_override_flag = pic->slice.deblocking_filter_override_flag,
      .slice_temporal_mvp_enabled_flag = pic->slice.slice_temporal_mvp_enabled_flag,
   };

   if (pic->pic.deblocking_filter_override_enabled_flag && pic->slice.deblocking_filter_override_flag) {
      slice_header_param.deblocking_filter_disabled = pic->slice.slice_deblocking_filter_disabled_flag;
      slice_header_param.beta_offset_div2 = pic->slice.slice_beta_offset_div2;
      slice_header_param.tc_offset_div2 = pic->slice.slice_tc_offset_div2;
   } else if (pic->pic.deblocking_filter_control_present_flag) {
      slice_header_param.deblocking_filter_disabled = pic->pic.pps_deblocking_filter_disabled_flag;
      slice_header_param.beta_offset_div2 = pic->pic.pps_beta_offset_div2;
      slice_header_param.tc_offset_div2 = pic->pic.pps_tc_offset_div2;
   }

   if (pic->pic.pps_loop_filter_across_slices_enabled_flag &&
       (pic->slice.slice_sao_luma_flag || !slice_header_param.deblocking_filter_disabled))
      slice_header_param.loop_filter_across_slices_enabled = pic->slice.slice_loop_filter_across_slices_enabled_flag;
   else
      slice_header_param.loop_filter_across_slices_enabled = pic->pic.pps_loop_filter_across_slices_enabled_flag;

   for (unsigned i = 0; i < 32; i++)
      slice_header_param.lt_idx_sps[i] = pic->slice.lt_idx_sps[i];

   for (unsigned i = 0; i < 15; i++) {
      slice_header_param.reference_list0_modifications[i] = pic->slice.ref_pic_lists_modification.list_entry_l0[i];
      slice_header_param.reference_list1_modifications[i] = pic->slice.ref_pic_lists_modification.list_entry_l1[i];
   }

   for (unsigned i = 0; i < 16; i++) {
      slice_header_param.poc_lsb_lt[i] = pic->slice.poc_lsb_lt[i];
      slice_header_param.used_by_curr_pic_lt_flag[i] = pic->slice.used_by_curr_pic_lt_flag[i];
   }

   for (unsigned i = 0; i < 48; i++) {
      slice_header_param.delta_poc_msb_present_flag[i] = pic->slice.delta_poc_msb_present_flag[i];
      slice_header_param.delta_poc_msb_cycle_lt[i] = pic->slice.delta_poc_msb_cycle_lt[i];
   }

   if (!slice_header_param.short_term_ref_pic_set_sps_flag) {
      copy_st_ref_pic_set(&pic->seq.st_ref_pic_set[pic->seq.num_short_term_ref_pic_sets], &st_rps);
      slice_header_param.p_short_term_ref_pic_set = &st_rps;
   }

   if (encode_param.picture_type == MMLIB_ENC_HEVC_PICTURE_TYPE_B && vid->caps->hevc.b_l0_refs <= slice_header_param.num_ref_idx_l0_active_minus1) {
      slice_header_param.num_ref_idx_active_override_flag = true;
      slice_header_param.num_ref_idx_l0_active_minus1 = vid->caps->hevc.b_l0_refs - 1;
   }

   struct ac_video_enc_encode_cmd cmd = {
      .rc_method = rate_control_method(pic->rc[0].rate_ctrl_method),
      .codec_param.hevc = {
         .p_encode_param = &encode_param,
         .p_slice_header_param = &slice_header_param,
         .p_sps_param = &vid->hevc.sps_param,
         .p_pps_param = &vid->hevc.pps_param,
      },
   };

   uint32_t max_padding_width = vid->caps->width_alignment - 2;
   uint32_t max_padding_height = vid->caps->height_alignment - 2;
   uint32_t aligned_width = align(vid->base.width, vid->caps->width_alignment);
   uint32_t aligned_height = align(vid->base.height, vid->caps->height_alignment);

   if (aligned_width > target->width)
      cmd.padding_width = aligned_width - target->width;
   if (aligned_height > target->height)
      cmd.padding_height = aligned_height - target->height;

   /* Input surface can be smaller if the difference is within padding bounds. */
   if (cmd.padding_width > max_padding_width || cmd.padding_height > max_padding_height)
      ERROR("Input surface size doesn't match aligned size\n");

   if (pic->seq.conformance_window_flag) {
      uint32_t pad_w = (pic->seq.conf_win_left_offset + pic->seq.conf_win_right_offset) * 2;
      uint32_t pad_h = (pic->seq.conf_win_top_offset + pic->seq.conf_win_bottom_offset) * 2;
      cmd.padding_width = CLAMP(pad_w, cmd.padding_width, max_padding_width);
      cmd.padding_height = CLAMP(pad_h, cmd.padding_height, max_padding_height);
   }

   encode_param.picture_width = aligned_width - cmd.padding_width;
   encode_param.picture_height = aligned_height - cmd.padding_height;
   encode_param.pic_width_in_luma_samples = aligned_width;
   encode_param.pic_height_in_luma_samples = aligned_height;

   /* QP Map */
   if (pic->roi.num) {
      status = encode_cmd_qp_map(vid, aligned_width, aligned_height, &pic->roi, &cmd);
      if (status == MMLIB_STATUS_OK)
         encode_param.qp_map_type = MMLIB_ENC_QP_MAP_TYPE_DELTA;
   }

   /* EFC */
   if (vid->efc_param.color_format_conversion_formats != MMLIB_ENC_COLOR_FORMAT_CONVERSION_NONE)
      encode_param.p_color_format_conversion_param = &vid->efc_param;

   /* References */
   mmlib_enc_hevc_reference_picture_info *l0_refs[ARRAY_SIZE(vid->hevc.l0_refs)];
   mmlib_enc_hevc_reference_picture_info *l1_refs[ARRAY_SIZE(vid->hevc.l1_refs)];

   encode_param.pp_list0_reference_pictures = l0_refs;
   encode_param.pp_list1_reference_pictures = l1_refs;
   encode_param.num_list0_reference_pictures = count_ref_frames(pic->ref_list0, ARRAY_SIZE(pic->ref_list0));
   encode_param.num_list1_reference_pictures = count_ref_frames(pic->ref_list1, ARRAY_SIZE(pic->ref_list1));

   if (encode_param.picture_type == MMLIB_ENC_HEVC_PICTURE_TYPE_B)
      encode_param.num_list0_reference_pictures = MIN2(vid->caps->hevc.b_l0_refs, encode_param.num_list0_reference_pictures);

   for (uint32_t i = 0; i < encode_param.num_list0_reference_pictures; i++) {
      struct pipe_h265_enc_dpb_entry *ref = &pic->dpb[pic->ref_list0[i]];
      vid->hevc.l0_refs[i].reference_picture_index = pic->ref_list0[i];
      vid->hevc.l0_refs[i].picture_type = hevc_picture_type(ref->picture_type);
      vid->hevc.l0_refs[i].is_long_term = ref->is_ltr;
      vid->hevc.l0_refs[i].picture_order_cnt = ref->pic_order_cnt;
      l0_refs[i] = &vid->hevc.l0_refs[i];

      if (vid->caps->separate_refs) {
         cmd.ref0_va[i] = si_enc_buf_address(vid, vid->dpb[pic->ref_list0[i]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
         if (vid->enc->param.preencode)
            cmd.preencode.ref0_va[i] = si_enc_buf_address(vid, vid->pre_dpb[pic->ref_list0[i]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
      }
   }

   for (uint32_t i = 0; i < encode_param.num_list1_reference_pictures; i++) {
      struct pipe_h265_enc_dpb_entry *ref = &pic->dpb[pic->ref_list1[i]];
      vid->hevc.l1_refs[i].reference_picture_index = pic->ref_list1[i];
      vid->hevc.l1_refs[i].picture_type = hevc_picture_type(ref->picture_type);
      vid->hevc.l1_refs[i].is_long_term = ref->is_ltr;
      vid->hevc.l1_refs[i].picture_order_cnt = ref->pic_order_cnt;
      l1_refs[i] = &vid->hevc.l1_refs[i];

      if (vid->caps->separate_refs) {
         cmd.ref1_va[i] = si_enc_buf_address(vid, vid->dpb[pic->ref_list1[i]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
         if (vid->enc->param.preencode)
            cmd.preencode.ref1_va[i] = si_enc_buf_address(vid, vid->pre_dpb[pic->ref_list1[i]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
      }
   }

   /* Recon */
   status = encode_cmd_setup_dpb(vid, MAX2(pic->seq.sps_max_dec_pic_buffering_minus1[0] + 1, pic->dpb_size), pic->dpb_curr_pic);
   if (status != MMLIB_STATUS_OK)
      return status;

   if (!vid->caps->separate_refs) {
      encode_param.reconstructed_picture_index = pic->dpb_curr_pic;
   } else {
      cmd.recon_va = si_enc_buf_address(vid, vid->dpb[pic->dpb_curr_pic], RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
      if (vid->enc->param.preencode)
         cmd.preencode.recon_va = si_enc_buf_address(vid, vid->pre_dpb[pic->dpb_curr_pic], RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
   }

   unsigned bs_offset = 0;
   vid->fb->data = encode_cmd_get_headers(vid, &pic->raw_headers, &bs_offset);

   return encode_cmd_build(vid, target, bs_offset, &cmd);
}

static mmlib_status si_enc_av1(struct si_video_enc *vid, struct pipe_video_buffer *target)
{
   struct si_screen *sscreen = (struct si_screen *)vid->screen;
   struct pipe_av1_enc_picture_desc *pic = vid->av1.desc;
   mmlib_status status;

   uint32_t num_temporal_layers = MAX2(1, pic->seq.num_temporal_layers);

   mmlib_enc_av1_encode_param encode_param = {
      .task_id = vid->task_id++,
      .initialize = !vid->enc,
      .temporal_layer_index = pic->temporal_id,
      .enable_palette_encoding = pic->palette_mode_enable,
      .speed_quality_preset = pic->quality_modes.preset_mode + 1,
      .encode_latency = sscreen->multimedia_debug_flags & DBG(LOW_LATENCY_ENCODE) ? 1000 : 0,
      .max_num_temporal_layers = num_temporal_layers,
      .max_num_tile_outputs = 1,
   };

   if (!vid->enc) {
      struct ac_video_enc_session_param param = {
         .codec = AC_VIDEO_CODEC_AV1,
         .sub_sample = AC_VIDEO_SUBSAMPLE_420,
         .max_width = pic->frame_width,
         .max_height = pic->frame_height,
         .max_bit_depth = pic->seq.bit_depth_minus8 + 8,
         .preencode = vid->caps->preencode && pic->quality_modes.pre_encode_mode,
         .max_num_temporal_layers = num_temporal_layers,
      };

      status = si_enc_init_encoder(vid, &param);
      if (status != MMLIB_STATUS_OK) {
         ERROR("Failed to create av1 encoder");
         return status;
      }
   }

   vid->av1.seq_param = (mmlib_enc_av1_sequence_header_param){
      .profile = enc_profile(vid->base.profile),
      .still_picture = pic->seq.seq_bits.still_picture,
      .reduced_still_picture_header = pic->seq.seq_bits.reduced_still_picture_header,
      .max_frame_width_minus1 = align(pic->frame_width, vid->caps->width_alignment) - 1,
      .max_frame_height_minus1 = align(pic->frame_height, vid->caps->height_alignment) - 1,
      .frame_id_numbers_present_flag = pic->seq.seq_bits.frame_id_number_present_flag,
      .delta_frame_id_length_minus2 = pic->seq.delta_frame_id_length - 2,
      .additional_frame_id_length_minus1 = pic->seq.additional_frame_id_length - 1,
      .enable_order_hint = pic->seq.seq_bits.enable_order_hint,
      .force_screen_content_tools = pic->seq.seq_bits.force_screen_content_tools,
      .force_integer_mv = pic->seq.seq_bits.force_integer_mv,
      .order_hint_bits_minus1 = pic->seq.order_hint_bits - 1,
      .enable_cdef = pic->seq.seq_bits.enable_cdef,
      .bit_depth = pic->seq.bit_depth_minus8 + 8,
   };

   vid->av1.seq_param.frame_width_bits_minus1 = util_logbase2(vid->av1.seq_param.max_frame_width_minus1 + 1);
   vid->av1.seq_param.frame_height_bits_minus1 = util_logbase2(vid->av1.seq_param.max_frame_height_minus1 + 1);

   /* Tile Config */
   struct ac_video_enc_av1_tile_config tile_config = {
      .picture_width = vid->enc->param.max_width,
      .picture_height = vid->enc->param.max_height,
      .num_tile_cols = pic->tile_cols,
      .num_tile_rows = pic->tile_rows,
   };
   status = vid->enc->query_av1_tile_config(vid->enc, &tile_config);
   if (status != MMLIB_STATUS_OK) {
      ERROR("Failed to query tile config");
      return status;
   }

   encode_param.num_tile_cols = CLAMP(pic->tile_cols, tile_config.out.min_tile_cols, tile_config.out.max_tile_cols);
   encode_param.num_tile_rows = CLAMP(pic->tile_rows, tile_config.out.min_tile_rows, tile_config.out.max_tile_rows);
   encode_param.context_update_tile_id = pic->context_update_tile_id;

   /* Rate Control */
   bool update_rc = encode_param.initialize;
   mmlib_enc_rate_quality_control_layer_param *rc_layer_params[4];
   mmlib_enc_rate_quality_control_picture_param *rc_picture_params[4];

   mmlib_enc_rate_quality_control_session_param rc_session_param = {
      .rate_control_method = rate_control_method(pic->rc[0].rate_ctrl_method),
      .initial_buffer_fullness = pic->rc[0].vbv_buf_lv,
      .vbaq_mode = pic->quality_modes.vbaq_mode ? MMLIB_ENC_VBAQ_MODE_AUTO : MMLIB_ENC_VBAQ_MODE_NONE,
   };

   mmlib_enc_rate_quality_control_config rc_config = {
      .p_session_param = &rc_session_param,
      .num_temporal_layers = num_temporal_layers,
      .num_layer_configurations = num_temporal_layers,
      .pp_layer_param = rc_layer_params,
      .num_picture_configurations = num_temporal_layers,
      .pp_picture_param = rc_picture_params,
   };

   for (unsigned i = 0; i < num_temporal_layers; i++) {
      mmlib_enc_rate_quality_control_layer_param rc_layer_param = {
         .temporal_layer_index = i,
         .target_bit_rate = pic->rc[i].target_bitrate,
         .peak_bit_rate = pic->rc[i].peak_bitrate,
         .frame_rate_numerator = pic->rc[i].frame_rate_num,
         .frame_rate_denominator = pic->rc[i].frame_rate_den,
         .vbv_buffer_size = pic->rc[i].vbv_buffer_size,
      };
      if (!rc_layer_param.frame_rate_numerator || !rc_layer_param.frame_rate_denominator) {
         rc_layer_param.frame_rate_numerator = 30;
         rc_layer_param.frame_rate_denominator = 1;
      }
      rc_config.pp_layer_param[i] = &vid->rc_layer_param[i];

      mmlib_enc_rate_quality_control_picture_param rc_picture_param = {
         .temporal_layer_index = i,
         .max_au_size_i = pic->rc[0].max_au_size,
         .max_au_size_p = pic->rc[0].max_au_size,
         .max_au_size_b = pic->rc[0].max_au_size,
         .qp_i = pic->rc[0].qp,
         .qp_p = pic->rc[0].qp_inter,
         .qp_b = pic->rc[0].qp_inter,
         .max_qp_i = pic->rc[0].max_qp ? pic->rc[0].max_qp : 255,
         .min_qp_i = pic->rc[0].min_qp,
         .max_qp_p = pic->rc[0].max_qp ? pic->rc[0].max_qp : 255,
         .min_qp_p = pic->rc[0].min_qp,
         .max_qp_b = pic->rc[0].max_qp ? pic->rc[0].max_qp : 255,
         .min_qp_b = pic->rc[0].min_qp,
         .enable_filler_data =
            rc_session_param.rate_control_method == MMLIB_ENC_RATE_CONTROL_METHOD_CBR &&
            pic->rc[0].fill_data_enable,
         .skip_frame_enable = pic->rc[0].skip_frame_enable,
         .enforce_hrd = pic->rc[0].enforce_hrd,
         .qvbr_quality_level = pic->rc[0].vbr_quality_factor,
      };
      rc_config.pp_picture_param[i] = &vid->rc_picture_param[i];

      update_rc |= encode_cmd_update_rc(vid, i, &rc_layer_param, &rc_picture_param);
   }

   if (update_rc)
      encode_param.p_rate_quality_control_config = &rc_config;

   /* Intra Refresh */
   encode_param.intra_refresh_mode = pic->intra_refresh.mode;
   encode_param.intra_refresh_offset = pic->intra_refresh.offset;
   encode_param.intra_refresh_size = pic->intra_refresh.region_size;

   /* Frame Header */
   mmlib_enc_av1_uncompressed_header_param frame_header_param = {
      .frame_type = av1_frame_type(pic->frame_type),
      .show_frame = pic->show_frame,
      .showable_frame = pic->showable_frame,
      .error_resilient_mode = pic->error_resilient_mode,
      .disable_cdf_update = pic->disable_cdf_update,
      .allow_screen_content_tools = pic->allow_screen_content_tools,
      .force_integer_mv = pic->force_integer_mv,
      .current_frame_id = pic->current_frame_id,
      .order_hint = pic->order_hint,
      .primary_reference_frame = MMLIB_ENC_AV1_REFERENCE_FRAME_INVALID,
      .p_buffer_removal_time = NULL,
      .refresh_frame_flags = pic->refresh_frame_flags,
      .render_and_frame_size_different = pic->enable_render_size,
      .render_width_minus1 = pic->render_width_minus_1,
      .render_height_minus1 = pic->render_height_minus_1,
      .allow_intra_bc = pic->allow_intrabc,
      .frame_refs_short_signaling = pic->frame_refs_short_signaling,
      .last_frame_idx = pic->last_frame_idx,
      .gold_frame_idx = pic->gold_frame_idx,
      .allow_high_precision_mv = pic->allow_high_precision_mv,
      .interpolation_filter = pic->interpolation_filter,
      .is_motion_mode_switchable = pic->is_motion_mode_switchable,
      .use_ref_frame_mvs = pic->use_ref_frame_mvs,
      .disable_frame_end_update_cdf = pic->disable_frame_end_update_cdf,
      .y_dc_delta_q = pic->quantization.y_dc_delta_q,
      .u_dc_delta_q = pic->quantization.u_dc_delta_q,
      .u_ac_delta_q = pic->quantization.u_ac_delta_q,
      .v_dc_delta_q = pic->quantization.v_dc_delta_q,
      .v_ac_delta_q = pic->quantization.v_ac_delta_q,
      .delta_q_present = pic->quantization.delta_q_present,
      .delta_q_res = pic->quantization.delta_q_res,
      .delta_lf_present = pic->loop_filter.delta_lf_present,
      .delta_lf_res = pic->loop_filter.delta_lf_res,
      .delta_lf_multi = pic->loop_filter.delta_lf_multi,
      .loop_filter_sharpness = pic->loop_filter.sharpness_level,
      .loop_filter_delta_enabled = pic->loop_filter.mode_ref_delta_enabled,
      .cdef_bits = pic->cdef.cdef_bits,
      .cdef_damping_minus3 = pic->cdef.cdef_damping_minus_3,
      .tx_mode = pic->tx_mode,
      .reference_select = MMLIB_ENC_AV1_REFERENCE_SELECT_SINGLE,
      .skip_mode_present = pic->skip_mode_present,
      .reduced_tx_set = pic->reduced_tx_set,
   };

   for (unsigned i = 0; i < MMLIB_ENC_AV1_NUM_REF_FRAMES; i++)
      frame_header_param.ref_order_hint[i] = pic->ref_order_hint[i];

   for (unsigned i = 0; i < MMLIB_ENC_AV1_REFERENCE_FRAME_MAX; i++) {
      frame_header_param.ref_frame_idx[i] = pic->ref_frame_idx[i];
      frame_header_param.delta_frame_id_minus1[i] = pic->delta_frame_id_minus_1[i];
   }

   frame_header_param.loop_filter_level[0] = pic->loop_filter.filter_level[0];
   frame_header_param.loop_filter_level[1] = pic->loop_filter.filter_level[1];
   frame_header_param.loop_filter_level[2] = pic->loop_filter.filter_level_u;
   frame_header_param.loop_filter_level[3] = pic->loop_filter.filter_level_v;

   for (unsigned i = 0; i < 8; i++) {
      frame_header_param.update_ref_delta[i] = pic->loop_filter.mode_ref_delta_update;
      frame_header_param.loop_filter_ref_deltas[i] = pic->loop_filter.ref_deltas[i];
   }

   for (unsigned i = 0; i < 2; i++) {
      frame_header_param.update_mode_delta[i] = pic->loop_filter.mode_ref_delta_update;
      frame_header_param.loop_filter_mode_deltas[i] = pic->loop_filter.mode_deltas[i];
   }

   for (unsigned i = 0; i < 8; i++) {
      frame_header_param.cdef_y_pri_strength[i] = pic->cdef.cdef_y_strengths[i] >> 2;
      frame_header_param.cdef_uv_pri_strength[i] = pic->cdef.cdef_uv_strengths[i]>> 2;
      frame_header_param.cdef_y_sec_strength[i] = pic->cdef.cdef_y_strengths[i] & 0x3;
      frame_header_param.cdef_uv_sec_strength[i] = pic->cdef.cdef_uv_strengths[i] & 0x3;
   }

   struct ac_video_enc_encode_cmd cmd = {
      .rc_method = rate_control_method(pic->rc[0].rate_ctrl_method),
      .codec_param.av1 = {
         .p_encode_param = &encode_param,
         .p_uncompressed_header_param = &frame_header_param,
         .p_sequence_header_param = &vid->av1.seq_param,
      },
   };

   uint32_t max_padding_width = vid->caps->width_alignment - 2;
   uint32_t max_padding_height = vid->caps->height_alignment - 2;
   uint32_t aligned_width = align(pic->seq.pic_width_in_luma_samples, vid->caps->width_alignment);
   uint32_t aligned_height = align(pic->seq.pic_height_in_luma_samples, vid->caps->height_alignment);

   if (vid->caps->height_alignment == 16 &&
       !(pic->seq.pic_height_in_luma_samples % 8) && (pic->seq.pic_height_in_luma_samples % 16))
      aligned_height = pic->seq.pic_height_in_luma_samples + 2;

   if (aligned_width > target->width)
      cmd.padding_width = aligned_width - target->width;
   if (aligned_height > target->height)
      cmd.padding_height = aligned_height - target->height;

   /* Input surface can be smaller if the difference is within padding bounds. */
   if (cmd.padding_width > max_padding_width || cmd.padding_height > max_padding_height)
      ERROR("Input surface size doesn't match aligned size\n");

   cmd.padding_width = MAX2(cmd.padding_width, aligned_width - pic->seq.pic_width_in_luma_samples);
   cmd.padding_height = MAX2(cmd.padding_height, aligned_height - pic->seq.pic_height_in_luma_samples);

   encode_param.frame_width = aligned_width;
   encode_param.frame_height = aligned_height;

   /* QP Map */
   if (pic->roi.num) {
      status = encode_cmd_qp_map(vid, aligned_width, aligned_height, &pic->roi, &cmd);
      if (status == MMLIB_STATUS_OK)
         encode_param.qp_map_type = MMLIB_ENC_QP_MAP_TYPE_DELTA;
   }

   /* EFC */
   if (vid->efc_param.color_format_conversion_formats != MMLIB_ENC_COLOR_FORMAT_CONVERSION_NONE)
      encode_param.p_color_format_conversion_param = &vid->efc_param;

   /* References */
   unsigned ref_idx[7];
   unsigned num_refs = 0;
   unsigned num_l0_refs = count_ref_frames(pic->ref_list0, ARRAY_SIZE(pic->ref_list0));
   unsigned num_l1_refs = count_ref_frames(pic->ref_list1, ARRAY_SIZE(pic->ref_list1));

   if (num_l0_refs + num_l1_refs >= 2 &&
       (pic->compound_reference_mode != 0 || vid->caps->av1.single_refs == 1))
      frame_header_param.reference_select = MMLIB_ENC_AV1_REFERENCE_SELECT_COMPOUND;

   if (pic->primary_ref_frame != 7 && num_l0_refs)
      frame_header_param.primary_reference_frame = pic->ref_list0[0];

   for (unsigned i = 0; i < num_l0_refs; i++)
      ref_idx[num_refs++] = pic->ref_list0[i];

   for (unsigned i = 0; i < num_l1_refs; i++)
      ref_idx[num_refs++] = pic->ref_list1[i];

   for (unsigned i = 0; i < num_refs; i++) {
      unsigned idx = ref_idx[i];
      struct pipe_av1_enc_dpb_entry *ref = &pic->dpb[pic->dpb_ref_frame_idx[idx]];
      vid->av1.refs[i].reference_picture_index = pic->dpb_ref_frame_idx[idx];
      vid->av1.refs[i].frame_type = av1_frame_type(ref->frame_type);
      vid->av1.refs[i].frame_id = ref->frame_id;
      vid->av1.refs[i].order_hint = ref->order_hint;
      encode_param.references[idx] = &vid->av1.refs[i];

      if (vid->caps->separate_refs) {
         cmd.ref0_va[idx] = si_enc_buf_address(vid, vid->dpb[pic->dpb_ref_frame_idx[idx]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
         if (vid->enc->param.preencode)
            cmd.preencode.ref0_va[idx] = si_enc_buf_address(vid, vid->pre_dpb[pic->dpb_ref_frame_idx[idx]], RADEON_USAGE_READ, RADEON_DOMAIN_VRAM);
      }
   }

   /* Recon */
   status = encode_cmd_setup_dpb(vid, pic->dpb_size, pic->dpb_curr_pic);
   if (status != MMLIB_STATUS_OK)
      return status;

   if (!vid->caps->separate_refs) {
      encode_param.reconstructed_picture_index = pic->dpb_curr_pic;
   } else {
      cmd.recon_va = si_enc_buf_address(vid, vid->dpb[pic->dpb_curr_pic], RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
      if (vid->enc->param.preencode)
         cmd.preencode.recon_va = si_enc_buf_address(vid, vid->pre_dpb[pic->dpb_curr_pic], RADEON_USAGE_READWRITE, RADEON_DOMAIN_VRAM);
   }

   unsigned bs_offset = 0;
   vid->fb->data = encode_cmd_get_headers(vid, &pic->raw_headers, &bs_offset);

   return encode_cmd_build(vid, target, bs_offset, &cmd);
}

static int si_enc_end_frame(struct pipe_video_codec *encoder, struct pipe_video_buffer *target,
                            struct pipe_picture_desc *picture)
{
   struct si_video_enc *vid = (struct si_video_enc *)encoder;
   struct pipe_video_buffer *target_copy = NULL;
   mmlib_status status;

   if (vid->efc_target) {
      target = vid->efc_target;
      vid->efc_target = NULL;
   } else {
      vid->efc_param.color_format_conversion_formats = MMLIB_ENC_COLOR_FORMAT_CONVERSION_NONE;
   }

   if (!vid->bs_buffer)
      ERROR("No bitstream buffer");

   if (vid->error)
      return 1;

   if (target->height % vid->caps->input_alignment) {
      if (si_screen(vid->screen)->has_gfx_compute) {
         target_copy = vid->base.context->create_video_buffer(vid->base.context, target);
         if (!target_copy) {
            ERROR("Failed to create input buffer copy");
            return 1;
         }
         struct vl_video_buffer *src = (struct vl_video_buffer *)target;
         struct vl_video_buffer *dst = (struct vl_video_buffer *)target_copy;
         for (unsigned i = 0; i < 3; i++) {
            if (!dst->resources[i])
               break;
            struct pipe_box box = {
               .width = util_format_get_plane_width(target->buffer_format, i, target->width),
               .height = util_format_get_plane_height(target->buffer_format, i, target->height),
               .depth = 1,
            };
            si_resource_copy_region(vid->base.context, dst->resources[i], 0, 0, 0, 0, src->resources[i], 0, &box);
         }
         vid->base.context->flush(vid->base.context, NULL, 0);
         target = target_copy;
      } else {
         ERROR("%ux%u aligned input surface required", vid->caps->input_alignment, vid->caps->input_alignment);
         return 1;
      }
   }

   switch (u_reduce_video_profile(vid->base.profile)) {
   case PIPE_VIDEO_FORMAT_MPEG4_AVC:
      vid->avc.desc = (struct pipe_h264_enc_picture_desc *)picture;
      status = si_enc_h264(vid, target);
      break;

   case PIPE_VIDEO_FORMAT_HEVC:
      vid->hevc.desc = (struct pipe_h265_enc_picture_desc *)picture;
      status = si_enc_h265(vid, target);
      break;

   case PIPE_VIDEO_FORMAT_AV1:
      vid->av1.desc = (struct pipe_av1_enc_picture_desc *)picture;
      status = si_enc_av1(vid, target);
      break;

   default:
      ERROR("Unsupported codec");
      status = MMLIB_STATUS_UNSUPPORTED;
      break;
   }

   if (status == MMLIB_STATUS_OK) {
      if (si_enc_flush(vid, picture->flush_flags, picture->out_fence) == 0)
         vid->fb->submitted = true;
      else
         status = MMLIB_STATUS_FAIL;
   }

   if (target_copy)
      target_copy->destroy(target_copy);

   return status == MMLIB_STATUS_OK ? 0 : 1;
}

static void si_enc_get_feedback(struct pipe_video_codec *encoder,
                                void *feedback,
                                unsigned *size,
                                struct pipe_enc_feedback_metadata *metadata)
{
   struct si_video_enc *vid = (struct si_video_enc *)encoder;
   struct si_screen *sscreen = (struct si_screen *)vid->screen;
   struct si_vid_enc_fb_buffer *fb = feedback;

   if (!fb->submitted) {
      *size = 0;
      metadata->present_metadata = PIPE_VIDEO_FEEDBACK_METADATA_TYPE_ENCODE_RESULT;
      metadata->encode_result = PIPE_VIDEO_FEEDBACK_METADATA_ENCODE_FLAG_FAILED;
      FREE(fb->data);
      si_resource_reference(&fb->res, NULL);
      FREE(fb);
      return;
   }

   uint8_t *ptr = vid->ws->buffer_map(vid->ws, fb->res->buf, NULL,
                                       PIPE_MAP_READ_WRITE | RADEON_MAP_TEMPORARY);

   struct ac_video_enc_feedback feedback_param = {
      .codec = vid->enc->param.codec,
      .feedback_ptr = ptr,
   };
   ac_video_enc_read_feedback(sscreen->mmlib, &sscreen->info, &feedback_param);
   *size = feedback_param.out.bitstream_size;

   struct ac_video_enc_statistics statistics_param = {
      .codec = vid->enc->param.codec,
      .statistics_ptr = ptr + vid->caps->feedback_size,
   };
   ac_video_enc_read_statistics(sscreen->mmlib, &sscreen->info, &statistics_param);

   vid->ws->buffer_unmap(vid->ws, fb->res->buf);

   metadata->present_metadata = PIPE_VIDEO_FEEDBACK_METADATA_TYPE_CODEC_UNIT_LOCATION |
                                PIPE_VIDEO_FEEDBACK_METADATA_TYPE_ENCODE_RESULT;
   metadata->encode_result = PIPE_VIDEO_FEEDBACK_METADATA_ENCODE_FLAG_OK;

   if (!*size || *size > fb->buffer_size || feedback_param.out.status != MMLIB_ENC_FEEDBACK_STATUS_OK) {
      metadata->encode_result = PIPE_VIDEO_FEEDBACK_METADATA_ENCODE_FLAG_FAILED;
      *size = 0;
   }

   if (vid->caps->feedback.avg_qp) {
      metadata->present_metadata |= PIPE_VIDEO_FEEDBACK_METADATA_TYPE_AVERAGE_FRAME_QP;
      metadata->average_frame_qp = statistics_param.out.average_qp;
   }

   if (fb->data) {
      struct si_enc_feedback_data *data = fb->data;
      metadata->codec_unit_metadata_count = data->num_segments;
      for (unsigned i = 0; i < data->num_segments; i++) {
         metadata->codec_unit_metadata[i].offset = data->segments[i].offset;
         if (data->segments[i].is_slice) {
            metadata->codec_unit_metadata[i].offset += feedback_param.out.bitstream_offset;
            metadata->codec_unit_metadata[i].size = *size;
            metadata->codec_unit_metadata[i].flags = 0;
         } else {
            metadata->codec_unit_metadata[i].size = data->segments[i].size;
            metadata->codec_unit_metadata[i].flags = PIPE_VIDEO_CODEC_UNIT_LOCATION_FLAG_SINGLE_NALU;
         }
      }
      FREE(fb->data);
      fb->data = NULL;
   } else {
      metadata->codec_unit_metadata_count = 1;
      metadata->codec_unit_metadata[0].offset = feedback_param.out.bitstream_offset;
      metadata->codec_unit_metadata[0].size = *size;
      metadata->codec_unit_metadata[0].flags = 0;
   }

   si_resource_reference(&fb->res, NULL);
   FREE(fb);
}

static int si_enc_fence_wait(struct pipe_video_codec *encoder, struct pipe_fence_handle *fence,
                             uint64_t timeout)
{
   struct si_video_enc *vid = (struct si_video_enc *)encoder;

   return vid->ws->fence_wait(vid->ws, fence, timeout);
}

static void si_enc_destroy_fence(struct pipe_video_codec *encoder, struct pipe_fence_handle *fence)
{
   struct si_video_enc *vid = (struct si_video_enc *)encoder;

   vid->ws->fence_reference(vid->ws, &fence, NULL);
}

struct pipe_video_codec *si_create_video_encoder(struct pipe_context *context,
                                                 const struct pipe_video_codec *templ)
{
   struct si_context *sctx = (struct si_context *)context;
   struct radeon_winsys *ws = sctx->ws;

   struct si_video_enc *enc = CALLOC_STRUCT(si_video_enc);
   if (!enc)
      return NULL;

   enc->base = *templ;
   enc->base.context = context;
   enc->base.destroy = si_enc_destroy;
   enc->base.begin_frame = si_enc_begin_frame;
   enc->base.encode_bitstream = si_enc_encode_bitstream;
   enc->base.process_frame = si_enc_process_frame;
   enc->base.end_frame = si_enc_end_frame;
   enc->base.get_feedback = si_enc_get_feedback;
   enc->base.fence_wait = si_enc_fence_wait;
   enc->base.destroy_fence = si_enc_destroy_fence;

   enc->screen = context->screen;
   enc->ws = ws;
   enc->caps = &sctx->screen->info.video_caps.enc[si_pipe_video_profile_to_codec(enc->base.profile)];

   return &enc->base;
}
