/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_mmlib_enc.h"
#include "ac_mmlib.h"
#include "util/u_memory.h"
#include "util/u_math.h"

struct ac_mmlib_encoder {
   struct ac_video_enc base;

   const struct ac_video_enc_codec_caps *caps;

   struct ac_mmlib_ctx ctx;
   mmlib_enc_operation op;
   mmlib_hw_info hw_info;
   mmlib_handle encoder;
   uint32_t fcb_off;
};

struct ac_mmlib_enc_buf_handle {
   mmlib_resource res;
   mmlib_buffer buf;
};

struct ac_mmlib_enc_surf_handle {
   mmlib_resource res;
   mmlib_surface_info surf;
};

static mmlib_enc_operation
to_mmlib_enc_operation(enum ac_video_codec codec)
{
   switch (codec) {
   case AC_VIDEO_CODEC_AVC:
      return MMLIB_ENC_OPERATION_AVC;
   case AC_VIDEO_CODEC_HEVC:
      return MMLIB_ENC_OPERATION_HEVC;
   case AC_VIDEO_CODEC_AV1:
      return MMLIB_ENC_OPERATION_AV1;
   default:
      UNREACHABLE("invalid codec");
   }
}

static mmlib_handle
mmlib_enc_fill_buf(uint64_t va, struct ac_mmlib_enc_buf_handle *handle)
{
   memset(handle, 0, sizeof(*handle));
   handle->buf.buffer = handle;
   handle->buf.gpu_address.addr = va;
   handle->res.resource_type = MMLIB_ENC_VIDEO_RESOURCE_TYPE_BUFFER;
   handle->res.handle = &handle->buf;
   return handle;
}

static mmlib_handle
mmlib_enc_fill_surf(struct ac_video_surface *surf, struct ac_mmlib_enc_surf_handle *handle)
{
   memset(handle, 0, sizeof(*handle));
   handle->surf.surface = surf;
   handle->surf.format = ac_mmlib_pixel_format_from_pipe(surf->format);
   handle->surf.swizzle = surf->planes[0].surf->u.gfx9.swizzle_mode;
   handle->surf.num_planes = surf->num_planes;

   for (uint32_t i = 0; i < surf->num_planes; i++) {
      handle->surf.plane[i].type = i ? MMLIB_PLANE_TYPE_CbCr : MMLIB_PLANE_TYPE_LUMA;
      handle->surf.plane[i].plane_address.address.addr = surf->planes[i].va;
      handle->surf.plane[i].width = surf->planes[i].surf->u.gfx9.surf_pitch;
      handle->surf.plane[i].height = surf->planes[i].surf->u.gfx9.surf_height;
      handle->surf.plane[i].pitch = surf->planes[i].surf->u.gfx9.surf_pitch;
      handle->surf.plane[i].swizzle_mode = surf->planes[i].surf->u.gfx9.swizzle_mode;
      handle->surf.plane[i].tile_swizzle = surf->planes[i].surf->tile_swizzle << 8;
      handle->surf.plane[i].size = surf->planes[i].surf->u.gfx9.surf_slice_size;
   }

   handle->res.resource_type = MMLIB_ENC_VIDEO_RESOURCE_TYPE_IMAGE;
   handle->res.handle = &handle->surf;
   return handle;
}

static mmlib_status
mmlib_enc_create(struct ac_video_enc *enc, struct ac_video_enc_session_param *param)
{
   struct ac_mmlib_encoder *e = (struct ac_mmlib_encoder *)enc;
   mmlib_status status = MMLIB_STATUS_UNSUPPORTED;

   mmlib_enc_query_encode_context_sizes_input context_sizes_in = {
      .encode_context_param = {
         .operation = e->op,
         .picture_width = param->max_width,
         .picture_height = param->max_height,
         .picture_width_unaligned = param->max_width,
         .picture_height_unaligned = param->max_height,
         .chroma_subsampling = (mmlib_video_subsample)param->sub_sample,
         .bit_depth = param->max_bit_depth,
         .num_reference_pictures = param->max_num_ref,
         .enable_preencode = param->preencode,
         .enable_two_pass_search_center_mode = param->preencode,
         .b_picture_enabled = true,
      },
   };
   mmlib_enc_query_encode_context_sizes_output context_sizes;
   status = e->ctx.enc.pfn_query_encode_context_sizes(e->ctx.handle, &context_sizes_in, &context_sizes);
   if (status != MMLIB_STATUS_OK)
      return status;

   enc->context_size = context_sizes.session_level_encode_context_size;
   enc->metadata_size = context_sizes.session_level_metadata_size;
   e->fcb_off = context_sizes.reference_picture_buffer_size;

   if (e->op == MMLIB_ENC_OPERATION_AVC) {
      mmlib_enc_avc_session_context_param context_param = {
         .usage = MMLIB_ENC_USAGE_GENERAL_PURPOSE,
         .max_picture_width = param->max_width,
         .max_picture_height = param->max_height,
         .chroma_subsampling = (mmlib_video_subsample)param->sub_sample,
         .bit_depth = param->max_bit_depth,
         .b_picture_enabled = true,
      };
      mmlib_enc_avc_create_encoder_input in = {
         .p_session_context_param = &context_param,
      };
      mmlib_enc_avc_create_encoder_output out;
      status = e->ctx.enc.pfn_avc_create_encoder(e->ctx.handle, &in, &out);
      if (status == MMLIB_STATUS_OK) {
         e->encoder = out.encoder_obj;
         enc->max_cmd_dw = out.max_cmd_data_size / 4;
      }
   } else if (e->op == MMLIB_ENC_OPERATION_HEVC) {
      mmlib_enc_hevc_session_context_param context_param = {
         .usage = MMLIB_ENC_USAGE_GENERAL_PURPOSE,
         .max_picture_width = param->max_width,
         .max_picture_height = param->max_height,
         .chroma_subsampling = (mmlib_video_subsample)param->sub_sample,
         .bit_depth = param->max_bit_depth,
      };
      mmlib_enc_hevc_create_encoder_input in = {
         .p_session_context_param = &context_param,
      };
      mmlib_enc_hevc_create_encoder_output out;
      status = e->ctx.enc.pfn_hevc_create_encoder(e->ctx.handle, &in, &out);
      if (status == MMLIB_STATUS_OK) {
         e->encoder = out.encoder_obj;
         enc->max_cmd_dw = out.max_cmd_data_size / 4;
      }
   } else if (e->op == MMLIB_ENC_OPERATION_AV1) {
      mmlib_enc_av1_session_context_param context_param = {
         .usage = MMLIB_ENC_USAGE_GENERAL_PURPOSE,
         .max_frame_width = align(param->max_width, e->caps->width_alignment),
         .max_frame_height = align(param->max_height, e->caps->height_alignment),
         .chroma_subsampling = (mmlib_video_subsample)param->sub_sample,
         .bit_depth = param->max_bit_depth,
      };
      mmlib_enc_av1_create_encoder_input in = {
         .p_session_context_param = &context_param,
      };
      mmlib_enc_av1_create_encoder_output out;
      status = e->ctx.enc.pfn_av1_create_encoder(e->ctx.handle, &in, &out);
      if (status == MMLIB_STATUS_OK) {
         uint32_t size;
         const void *data;
         status = e->ctx.enc.pfn_av1_get_cdf_default_table_data(e->ctx.handle, &size, &data);
         if (status == MMLIB_STATUS_OK) {
            e->encoder = out.encoder_obj;
            enc->max_cmd_dw = out.max_cmd_data_size / 4;
            enc->av1_cdf_table_size = size;
         } else {
            e->ctx.enc.pfn_av1_destroy_encoder(e->ctx.handle, out.encoder_obj);
         }
      }
   }

   return status;
}

static void
mmlib_enc_destroy(struct ac_video_enc *enc)
{
   struct ac_mmlib_encoder *e = (struct ac_mmlib_encoder *)enc;

   if (e->encoder) {
      if (e->op == MMLIB_ENC_OPERATION_AVC)
         e->ctx.enc.pfn_avc_destroy_encoder(e->ctx.handle, e->encoder);
      else if (e->op == MMLIB_ENC_OPERATION_HEVC)
         e->ctx.enc.pfn_hevc_destroy_encoder(e->ctx.handle, e->encoder);
      else if (e->op == MMLIB_ENC_OPERATION_AV1)
         e->ctx.enc.pfn_av1_destroy_encoder(e->ctx.handle, e->encoder);
   }

   FREE(e);
}

static int
mmlib_enc_build_init_cmd(struct ac_video_enc *enc, struct ac_video_enc_init_cmd *cmd)
{
   struct ac_mmlib_encoder *e = (struct ac_mmlib_encoder *)enc;
   struct ac_mmlib_enc_buf_handle buf[2];
   mmlib_status status;

   mmlib_enc_fill_buf(cmd->session_va, &buf[0]);
   mmlib_enc_fill_buf(cmd->metadata_va, &buf[1]);

   if (e->op == MMLIB_ENC_OPERATION_AVC) {
      mmlib_enc_avc_build_rate_quality_init_command_input in = {
         .initialize = cmd->initialize,
         .p_rate_quality_control_config = cmd->config,
         .encode_software_context_buffer_obj = &buf[0],
         .session_level_metadata_buffer_obj = &buf[1],
         .max_num_temporal_layers = enc->param.max_num_temporal_layers,
         .max_num_slice_outputs = 1,
      };
      mmlib_enc_avc_build_rate_quality_init_command_output out = {
         .p_cmd_buffer = cmd->cmd_buffer,
      };
      status = e->ctx.enc.pfn_avc_build_rate_quality_init_command(e->encoder, &in, &out);
      cmd->out.cmd_dw = out.cmd_data_size / 4;
   } else if (e->op == MMLIB_ENC_OPERATION_HEVC) {
      mmlib_enc_hevc_build_rate_quality_init_command_input in = {
         .initialize = cmd->initialize,
         .p_rate_quality_control_config = cmd->config,
         .encode_software_context_buffer_obj = &buf[0],
         .session_level_metadata_buffer_obj = &buf[1],
         .max_num_temporal_layers = enc->param.max_num_temporal_layers,
         .max_num_slice_outputs = 1,
      };
      mmlib_enc_hevc_build_rate_quality_init_command_output out = {
         .p_cmd_buffer = cmd->cmd_buffer,
      };
      status = e->ctx.enc.pfn_hevc_build_rate_quality_init_command(e->encoder, &in, &out);
      cmd->out.cmd_dw = out.cmd_data_size / 4;
   } else if (e->op == MMLIB_ENC_OPERATION_AV1) {
      mmlib_enc_av1_build_rate_quality_init_command_input in = {
         .initialize = cmd->initialize,
         .p_rate_quality_control_config = cmd->config,
         .encode_software_context_buffer_obj = &buf[0],
         .session_level_metadata_buffer_obj = &buf[1],
         .max_num_temporal_layers = enc->param.max_num_temporal_layers,
         .max_num_tile_outputs = 1,
      };
      mmlib_enc_av1_build_rate_quality_init_command_output out = {
         .p_cmd_buffer = cmd->cmd_buffer,
      };
      status = e->ctx.enc.pfn_av1_build_rate_quality_init_command(e->encoder, &in, &out);
      cmd->out.cmd_dw = out.cmd_data_size / 4;
   } else {
      status = MMLIB_STATUS_UNSUPPORTED;
   }

   return status;
}

static int
mmlib_enc_build_encode_cmd(struct ac_video_enc *enc, struct ac_video_enc_encode_cmd *cmd)
{
   struct ac_mmlib_encoder *e = (struct ac_mmlib_encoder *)enc;
   struct ac_mmlib_enc_buf_handle buf[17 * 4 + 6];
   struct ac_mmlib_enc_surf_handle surf[2];
   uint32_t num_buf = 0;
   uint32_t num_surf = 0;
   mmlib_status status;

   if (e->op == MMLIB_ENC_OPERATION_AVC) {
      mmlib_enc_avc_reference_picture_info l0_ref[16] = {0};
      mmlib_enc_avc_reference_picture_info l1_ref[16] = {0};
      mmlib_enc_avc_reference_picture_info *l0_refs[16];
      mmlib_enc_avc_reference_picture_info *l1_refs[16];
      mmlib_enc_avc_encode_param *avc = cmd->codec_param.avc.p_encode_param;

      avc->encode_software_context_buffer_obj = mmlib_enc_fill_buf(cmd->session_va, &buf[num_buf++]);
      if (cmd->context_va)
         avc->session_level_encode_context_buffer_obj = mmlib_enc_fill_buf(cmd->context_va, &buf[num_buf++]);
      if (cmd->metadata_va)
         avc->session_level_metadata_buffer_obj = mmlib_enc_fill_buf(cmd->metadata_va, &buf[num_buf++]);
      avc->feedback_buffer_obj = mmlib_enc_fill_buf(cmd->feedback_va, &buf[num_buf++]);
      avc->bitstream_buffer_obj = mmlib_enc_fill_buf(cmd->bitstream_va, &buf[num_buf++]);
      avc->bitstream_buffer_size = cmd->bitstream_size;

      avc->reconstructed_picture_obj = mmlib_enc_fill_buf(cmd->recon_va, &buf[num_buf++]);
      avc->reconstructed_picture_metadata_buffer_obj = mmlib_enc_fill_buf(cmd->recon_va + e->fcb_off, &buf[num_buf++]);
      for (unsigned i = 0; i < 16; i++) {
         if (cmd->ref0_va[i]) {
            uint64_t va = cmd->ref0_va[i];
            avc->pp_list0_reference_pictures[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
            avc->pp_list0_reference_pictures[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
         }
         if (cmd->ref1_va[i]) {
            uint64_t va = cmd->ref1_va[i];
            avc->pp_list1_reference_pictures[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
            avc->pp_list1_reference_pictures[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
         }
      }

      if (cmd->preencode.recon_va) {
         avc->reconstructed_picture_first_pass_obj = mmlib_enc_fill_buf(cmd->preencode.recon_va, &buf[num_buf++]);
         avc->reconstructed_picture_metadata_buffer_first_pass_obj = mmlib_enc_fill_buf(cmd->preencode.recon_va + e->fcb_off, &buf[num_buf++]);
         avc->pp_list0_reference_pictures_first_pass = l0_refs;
         avc->pp_list1_reference_pictures_first_pass = l1_refs;
         for (unsigned i = 0; i < 16; i++) {
            if (cmd->preencode.ref0_va[i]) {
               uint64_t va = cmd->preencode.ref0_va[i];
               avc->pp_list0_reference_pictures_first_pass[i] = &l0_ref[i];
               avc->pp_list0_reference_pictures_first_pass[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
               avc->pp_list0_reference_pictures_first_pass[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
            }
            if (cmd->preencode.ref1_va[i]) {
               uint64_t va = cmd->preencode.ref1_va[i];
               avc->pp_list1_reference_pictures_first_pass[i] = &l1_ref[i];
               avc->pp_list1_reference_pictures_first_pass[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
               avc->pp_list1_reference_pictures_first_pass[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
            }
         }
      }

      if (cmd->qp_map_surface.planes[0].surf)
         avc->qp_map_handle = mmlib_enc_fill_surf(&cmd->qp_map_surface, &surf[num_surf++]);

      avc->input_picture_handle = mmlib_enc_fill_surf(&cmd->encode_surface, &surf[num_surf++]);

      /* MMLIB bug, shouldn't use picture_width/height as coded size */
      avc->picture_width = align(avc->picture_width, e->caps->width_alignment);
      avc->picture_height = align(avc->picture_height, e->caps->height_alignment);

      mmlib_enc_avc_build_encode_command_output out = {
         .p_cmd_buffer = cmd->cmd_buffer,
      };
      status = e->ctx.enc.pfn_avc_build_encode_command(e->encoder, &cmd->codec_param.avc, &out);
      cmd->out.cmd_dw = out.cmd_data_size / 4;
   } else if (e->op == MMLIB_ENC_OPERATION_HEVC) {
      mmlib_enc_hevc_reference_picture_info l0_ref[16] = {0};
      mmlib_enc_hevc_reference_picture_info l1_ref[16] = {0};
      mmlib_enc_hevc_reference_picture_info *l0_refs[16];
      mmlib_enc_hevc_reference_picture_info *l1_refs[16];
      mmlib_enc_hevc_encode_param *hevc = cmd->codec_param.hevc.p_encode_param;

      hevc->encode_software_context_buffer_obj = mmlib_enc_fill_buf(cmd->session_va, &buf[num_buf++]);
      if (cmd->context_va)
         hevc->session_level_encode_context_buffer_obj = mmlib_enc_fill_buf(cmd->context_va, &buf[num_buf++]);
      if (cmd->metadata_va)
         hevc->session_level_metadata_buffer_obj = mmlib_enc_fill_buf(cmd->metadata_va, &buf[num_buf++]);
      hevc->feedback_buffer_obj = mmlib_enc_fill_buf(cmd->feedback_va, &buf[num_buf++]);
      hevc->bitstream_buffer_obj = mmlib_enc_fill_buf(cmd->bitstream_va, &buf[num_buf++]);
      hevc->bitstream_buffer_size = cmd->bitstream_size;

      hevc->reconstructed_picture_obj = mmlib_enc_fill_buf(cmd->recon_va, &buf[num_buf++]);
      hevc->reconstructed_picture_metadata_buffer_obj = mmlib_enc_fill_buf(cmd->recon_va + e->fcb_off, &buf[num_buf++]);
      for (unsigned i = 0; i < 16; i++) {
         if (cmd->ref0_va[i]) {
            uint64_t va = cmd->ref0_va[i];
            hevc->pp_list0_reference_pictures[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
            hevc->pp_list0_reference_pictures[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
         }
         if (cmd->ref1_va[i]) {
            uint64_t va = cmd->ref1_va[i];
            hevc->pp_list1_reference_pictures[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
            hevc->pp_list1_reference_pictures[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
         }
      }

      if (cmd->preencode.recon_va) {
         hevc->reconstructed_picture_first_pass_obj = mmlib_enc_fill_buf(cmd->preencode.recon_va, &buf[num_buf++]);
         hevc->reconstructed_picture_metadata_buffer_first_pass_obj = mmlib_enc_fill_buf(cmd->preencode.recon_va + e->fcb_off, &buf[num_buf++]);
         hevc->pp_list0_reference_pictures_first_pass = l0_refs;
         hevc->pp_list1_reference_pictures_first_pass = l1_refs;
         for (unsigned i = 0; i < 16; i++) {
            if (cmd->preencode.ref0_va[i]) {
               uint64_t va = cmd->preencode.ref0_va[i];
               hevc->pp_list0_reference_pictures_first_pass[i] = &l0_ref[i];
               hevc->pp_list0_reference_pictures_first_pass[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
               hevc->pp_list0_reference_pictures_first_pass[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
            }
            if (cmd->preencode.ref1_va[i]) {
               uint64_t va = cmd->preencode.ref1_va[i];
               hevc->pp_list1_reference_pictures_first_pass[i] = &l1_ref[i];
               hevc->pp_list1_reference_pictures_first_pass[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
               hevc->pp_list1_reference_pictures_first_pass[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
            }
         }
      }

      if (cmd->qp_map_surface.planes[0].surf)
         hevc->qp_map_handle = mmlib_enc_fill_surf(&cmd->qp_map_surface, &surf[num_surf++]);

      hevc->input_picture_handle = mmlib_enc_fill_surf(&cmd->encode_surface, &surf[num_surf++]);

      /* MMLIB bug, shouldn't use picture_width/height as coded size */
      hevc->picture_width = align(hevc->picture_width, e->caps->width_alignment);
      hevc->picture_height = align(hevc->picture_height, e->caps->height_alignment);

      mmlib_enc_hevc_build_encode_command_output out = {
         .p_cmd_buffer = cmd->cmd_buffer,
      };
      status = e->ctx.enc.pfn_hevc_build_encode_command(e->encoder, &cmd->codec_param.hevc, &out);
      cmd->out.cmd_dw = out.cmd_data_size / 4;
   } else if (e->op == MMLIB_ENC_OPERATION_AV1) {
      mmlib_enc_av1_reference_frame_info ref[7] = {0};
      mmlib_enc_av1_encode_param *av1 = cmd->codec_param.av1.p_encode_param;

      av1->encode_software_context_buffer_obj = mmlib_enc_fill_buf(cmd->session_va, &buf[num_buf++]);
      if (cmd->context_va)
         av1->session_level_encode_context_buffer_obj = mmlib_enc_fill_buf(cmd->context_va, &buf[num_buf++]);
      if (cmd->metadata_va)
         av1->session_level_metadata_buffer_obj = mmlib_enc_fill_buf(cmd->metadata_va, &buf[num_buf++]);
      av1->feedback_buffer_obj = mmlib_enc_fill_buf(cmd->feedback_va, &buf[num_buf++]);
      av1->cdf_default_tables_data_buffer_obj = mmlib_enc_fill_buf(cmd->av1_cdf_table_va, &buf[num_buf++]);
      av1->bitstream_buffer_obj = mmlib_enc_fill_buf(cmd->bitstream_va, &buf[num_buf++]);
      av1->bitstream_buffer_size = cmd->bitstream_size;

      av1->reconstructed_picture_obj = mmlib_enc_fill_buf(cmd->recon_va, &buf[num_buf++]);
      av1->reconstructed_picture_metadata_buffer_obj = mmlib_enc_fill_buf(cmd->recon_va + e->fcb_off, &buf[num_buf++]);
      for (unsigned i = 0; i < 7; i++) {
         if (cmd->ref0_va[i]) {
            uint64_t va = cmd->ref0_va[i];
            av1->references[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
            av1->references[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
         }
      }

      if (cmd->preencode.recon_va) {
         av1->reconstructed_picture_first_pass_obj = mmlib_enc_fill_buf(cmd->preencode.recon_va, &buf[num_buf++]);
         av1->reconstructed_picture_metadata_buffer_first_pass_obj = mmlib_enc_fill_buf(cmd->preencode.recon_va + e->fcb_off, &buf[num_buf++]);
         for (unsigned i = 0; i < 7; i++) {
            if (cmd->preencode.ref0_va[i]) {
               uint64_t va = cmd->preencode.ref0_va[i];
               av1->references_first_pass[i] = &ref[i];
               av1->references_first_pass[i]->reference_picture_obj = mmlib_enc_fill_buf(va, &buf[num_buf++]);
               av1->references_first_pass[i]->frame_level_metadata_buffer_obj = mmlib_enc_fill_buf(va + e->fcb_off, &buf[num_buf++]);
            }
         }
      }

      if (cmd->qp_map_surface.planes[0].surf)
         av1->qp_map_handle = mmlib_enc_fill_surf(&cmd->qp_map_surface, &surf[num_surf++]);

      av1->input_picture_handle = mmlib_enc_fill_surf(&cmd->encode_surface, &surf[num_surf++]);

      mmlib_enc_av1_build_encode_command_output out = {
         .p_cmd_buffer = cmd->cmd_buffer,
      };
      status = e->ctx.enc.pfn_av1_build_encode_command(e->encoder, &cmd->codec_param.av1, &out);
      cmd->out.cmd_dw = out.cmd_data_size / 4;
   } else {
      status =  MMLIB_STATUS_UNSUPPORTED;
   }

   return status;
}

static int
mmlib_enc_init_av1_cdf_table_buf(struct ac_video_enc *enc, void *ptr)
{
   struct ac_mmlib_encoder *e = (struct ac_mmlib_encoder *)enc;
   uint32_t size;
   const void *data;

   mmlib_status status = e->ctx.enc.pfn_av1_get_cdf_default_table_data(e->ctx.handle, &size, &data);
   if (status != MMLIB_STATUS_OK)
      return status;

   memcpy(ptr, data, size);
   return MMLIB_STATUS_OK;
}

static int
mmlib_enc_query_av1_tile_config(struct ac_video_enc *enc, struct ac_video_enc_av1_tile_config *config)
{
   struct ac_mmlib_encoder *e = (struct ac_mmlib_encoder *)enc;

   mmlib_enc_av1_query_tile_configuration_input in = {
      .picture_width = config->picture_width,
      .picture_height = config->picture_height,
      .num_tile_cols = config->num_tile_cols,
      .num_tile_rows = config->num_tile_rows,
   };
   mmlib_enc_av1_query_tile_configuration_output out;
   mmlib_status status = e->ctx.enc.pfn_av1_query_tile_configuration(e->ctx.handle, &in, &out);
   if (status != MMLIB_STATUS_OK)
      return status;

   config->out.min_tile_rows = out.min_tile_rows;
   config->out.max_tile_rows = out.max_tile_rows;
   config->out.min_tile_cols = out.min_tile_cols;
   config->out.max_tile_cols = out.max_tile_cols;
   config->out.min_tile_width = out.min_tile_width;
   config->out.max_tile_width = out.max_tile_width;
   config->out.min_tile_area = out.min_tile_area;
   config->out.max_tile_area = out.max_tile_area;
   config->out.tile_size_bytes_minus1 = out.tile_size_bytes_minus1;
   return MMLIB_STATUS_OK;
}

uint32_t
ac_mmlib_enc_dpb_size(struct ac_mmlib *mmlib, const struct radeon_info *info,
                      struct ac_video_enc_session_param *param)
{
   struct ac_mmlib_ctx ctx;

   ctx = mmlib->nve_enc;

   mmlib_enc_operation op = to_mmlib_enc_operation(param->codec);

   /* MMLIB: This actually does internal init ._. */
   if (!mmlib->nve_enc.enc.pfn_is_operation_supported(mmlib->nve_enc.handle, op))
      return 0;

   const struct ac_video_enc_codec_caps *caps = &info->video_caps.enc[param->codec];

   uint32_t size = 0;
   mmlib_enc_encode_context_param context_param = {
      .operation = to_mmlib_enc_operation(param->codec),
      .picture_width = align(param->max_width, caps->width_alignment),
      .picture_height = align(param->max_height, caps->height_alignment),
      .picture_width_unaligned = param->max_width,
      .picture_height_unaligned = param->max_height,
      .chroma_subsampling = (mmlib_video_subsample)param->sub_sample,
      .bit_depth = param->max_bit_depth,
      .num_reference_pictures = param->max_num_ref,
      .enable_preencode = param->preencode,
      .enable_two_pass_search_center_mode = param->preencode,
      .b_picture_enabled = true,
   };

   mmlib_enc_query_encode_context_sizes_input context_sizes_in = {
      .encode_context_param = context_param,
   };
   mmlib_enc_query_encode_context_sizes_output context_sizes;
   if (ctx.enc.pfn_query_encode_context_sizes(ctx.handle, &context_sizes_in, &context_sizes) == MMLIB_STATUS_OK)
      size = context_sizes.reference_picture_buffer_size + context_sizes.frame_level_metadata_size;

   return size;
}

void ac_mmlib_enc_read_feedback(struct ac_mmlib *mmlib, const struct radeon_info *info,
                                struct ac_video_enc_feedback *feedback)
{
   mmlib_hw_info hw_info = {
      .asic_family_id = info->family_id,
      .asic_revision_id = info->pci_rev_id,
      .asic_device_id = info->pci_id,
      .nve_hw_info = {
         .hardware_major_version = info->ip[AMD_IP_NVE_ENC].ver_major,
         .hardware_minor_version = info->ip[AMD_IP_NVE_ENC].ver_minor,
      },
   };

   if (feedback->codec == AC_VIDEO_CODEC_AVC) {
      mmlib_enc_avc_read_feedback_input in = {
         .p_hw_info = &hw_info,
         .p_feedback_buffer = feedback->feedback_ptr,
         .feedback_index = feedback->feedback_index,
         .num_feedback_slots = 1,
      };
      mmlib_enc_avc_read_feedback_output out;
      if (mmlib->nve_enc.enc.pfn_avc_read_feedback(&in, &out) == MMLIB_STATUS_OK) {
         feedback->out.task_id = out.task_id;
         feedback->out.status = out.status;
         feedback->out.bitstream_size = out.bitstream_size;
      }
   } else if (feedback->codec == AC_VIDEO_CODEC_HEVC) {
      mmlib_enc_hevc_read_feedback_input in = {
         .p_hw_info = &hw_info,
         .p_feedback_buffer = feedback->feedback_ptr,
         .feedback_index = feedback->feedback_index,
         .num_feedback_slots = 1,
      };
      mmlib_enc_hevc_read_feedback_output out;
      if (mmlib->nve_enc.enc.pfn_hevc_read_feedback(&in, &out) == MMLIB_STATUS_OK) {
         feedback->out.task_id = out.task_id;
         feedback->out.status = out.status;
         feedback->out.bitstream_size = out.bitstream_size;
      }
   } else if (feedback->codec == AC_VIDEO_CODEC_AV1) {
      mmlib_enc_av1_read_feedback_input in = {
         .p_hw_info = &hw_info,
         .p_feedback_buffer = feedback->feedback_ptr,
         .feedback_index = feedback->feedback_index,
         .num_feedback_slots = 1,
      };
      mmlib_enc_av1_read_feedback_output out;
      if (mmlib->nve_enc.enc.pfn_av1_read_feedback(&in, &out) == MMLIB_STATUS_OK) {
         feedback->out.task_id = out.task_id;
         feedback->out.status = out.status;
         feedback->out.bitstream_size = out.bitstream_size;
      }
   } else {
      feedback->out.status = MMLIB_ENC_FEEDBACK_STATUS_NOT_ENCODED;
   }
}

struct ac_video_enc *
ac_mmlib_create_video_encoder(struct ac_mmlib *mmlib, const struct radeon_info *info,
                              struct ac_video_enc_session_param *param)
{
   enum amd_ip_type ip_type;

   struct ac_mmlib_encoder *enc = CALLOC_STRUCT(ac_mmlib_encoder);
   if (!enc)
      return NULL;

   ip_type = AMD_IP_NVE_ENC;
   enc->ctx = mmlib->nve_enc;

   if (!(enc->ctx.supported_queue & MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_ENCODE))
      goto error;

   enc->op = to_mmlib_enc_operation(param->codec);
   enc->caps = &info->video_caps.enc[param->codec];

   if (!enc->ctx.enc.pfn_is_operation_supported(enc->ctx.handle, enc->op))
      goto error;

   if (mmlib_enc_create(&enc->base, param) != MMLIB_STATUS_OK)
      goto error;

   enc->base.ip_type = ip_type;
   enc->base.param = *param;
   enc->base.destroy = mmlib_enc_destroy;
   enc->base.init_av1_cdf_table_buf = mmlib_enc_init_av1_cdf_table_buf;
   enc->base.query_av1_tile_config = mmlib_enc_query_av1_tile_config;
   enc->base.build_init_cmd = mmlib_enc_build_init_cmd;
   enc->base.build_encode_cmd = mmlib_enc_build_encode_cmd;
   return &enc->base;

error:
   mmlib_enc_destroy(&enc->base);
   return NULL;
}
