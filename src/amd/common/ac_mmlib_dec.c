/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_mmlib_dec.h"
#include "ac_mmlib.h"
#include "util/u_memory.h"

struct ac_mmlib_decoder {
   struct ac_video_dec base;

   struct ac_mmlib_ctx ctx;
   mmlib_decode_type codec;
   mmlib_handle decoder;
};

static void
mmlib_dec_destroy(struct ac_video_dec *dec)
{
   struct ac_mmlib_decoder *d = (struct ac_mmlib_decoder *)dec;

   if (d->decoder)
      d->ctx.dec.pfn_destroy_decoder(d->decoder);
   FREE(d);
}

static int
mmlib_dec_init_session_buf(struct ac_video_dec *dec, void *ptr)
{
   struct ac_mmlib_decoder *d = (struct ac_mmlib_decoder *)dec;

   return d->ctx.dec.pfn_init_session_buffer(d->decoder, ptr);
}

static int
mmlib_dec_build_create_cmd(struct ac_video_dec *dec, struct ac_video_dec_create_cmd *cmd)
{
   struct ac_mmlib_decoder *d = (struct ac_mmlib_decoder *)dec;

   mmlib_cmd_size cmd_size;
   mmlib_status status = d->ctx.dec.pfn_get_create_cmd_size(d->decoder, &cmd_size);
   if (status != MMLIB_STATUS_OK)
      return status;

   assert(cmd_size.cmd_size <= dec->max_create_cmd_dw * 4);
   assert(cmd_size.embedded_size <= dec->embedded_size);

   mmlib_dec_buffer buffers[3];
   mmlib_dec_cmd_buffer buffer = {
      .buffers = buffers,
   };

   buffers[buffer.num_buffers++] = (mmlib_dec_buffer){
      .buffer_type = MMLIB_DEC_COMMAND_BUFFER,
      .buffer = &cmd->cmd_buffer,
      .cpu_ptr = cmd->cmd_buffer,
   };

   /* MMLIB: This should not be required */
   memset(cmd->cmd_buffer, 0, cmd_size.cmd_size);

   if (cmd->session_va) {
      buffers[buffer.num_buffers++] = (mmlib_dec_buffer){
         .buffer_type = MMLIB_DEC_SESSION_BUFFER,
         .buffer = &cmd->session_va,
         .gpu_address.addr = cmd->session_va,
      };
   }

   if (cmd->embedded_va) {
      buffers[buffer.num_buffers++] = (mmlib_dec_buffer){
         .buffer_type = MMLIB_DEC_EMBEDDED_BUFFER,
         .buffer = &cmd->embedded_va,
         .cpu_ptr = cmd->embedded_ptr,
         .gpu_address.addr = cmd->embedded_va,
      };
   }

   status = d->ctx.dec.pfn_build_create_cmd(d->decoder, &buffer);
   if (status != MMLIB_STATUS_OK)
      return status;

   cmd->out.cmd_dw = cmd_size.cmd_size / 4;
   return status;
}

static void
fill_surface(struct ac_video_surface *surface, mmlib_surface_info *surf)
{
   memset(surf, 0, sizeof(*surf));

   surf->surface = surface;
   surf->format = ac_mmlib_pixel_format_from_pipe(surface->format);
   surf->swizzle = surface->planes[0].surf->u.gfx9.swizzle_mode;
   surf->num_planes = util_format_get_num_planes(surface->format);

   for (unsigned i = 0; i < surf->num_planes; i++) {
      surf->plane[i].type = i ? MMLIB_PLANE_TYPE_CbCr : MMLIB_PLANE_TYPE_LUMA;
      surf->plane[i].plane_address.address.addr = surface->planes[i].va;
      surf->plane[i].width = surface->planes[i].surf->u.gfx9.surf_pitch;
      surf->plane[i].height = surface->planes[i].surf->u.gfx9.surf_height;
      surf->plane[i].pitch = surface->planes[i].surf->u.gfx9.surf_pitch;
      surf->plane[i].swizzle_mode = surface->planes[i].surf->u.gfx9.swizzle_mode;
      surf->plane[i].tile_swizzle = surface->planes[i].surf->tile_swizzle << 8;
      surf->plane[i].size = surface->planes[i].surf->u.gfx9.surf_slice_size;
   }
}

static int
mmlib_dec_build_decode_cmd(struct ac_video_dec *dec, struct ac_video_dec_decode_cmd *cmd)
{
   struct ac_mmlib_decoder *d = (struct ac_mmlib_decoder *)dec;

   mmlib_dec_cmd_param cmd_param = {
      .decode_extent = {
         .width = cmd->width,
         .height = cmd->height,
      },
      .display_extent = cmd_param.decode_extent,
      .codec = d->codec,
      .bsd_size = cmd->bitstream_size,
      .dpb_config = {
         .dynamic_dpb_tier1 = cmd->tier == AC_VIDEO_DEC_TIER1,
         .dynamic_dpb_tier2 = cmd->tier == AC_VIDEO_DEC_TIER2,
         .dynamic_dpb_tier3 = cmd->tier == AC_VIDEO_DEC_TIER3,
      },
      .dpb_array_size = dec->param.max_num_ref,
      .decode_config = {
         .low_latency = cmd->low_latency,
      },
   };

   memcpy(&cmd_param.video_codec_info, &cmd->codec_param, sizeof(cmd->codec_param));

   mmlib_cmd_size cmd_size;
   mmlib_status status = d->ctx.dec.pfn_get_decode_cmd_size(d->decoder, cmd_param, &cmd_size);
   if (status != MMLIB_STATUS_OK)
      return status;

   assert(cmd_size.cmd_size <= dec->max_decode_cmd_dw * 4);
   assert(cmd_size.embedded_size <= dec->embedded_size);

   mmlib_dec_buffer buffers[4];
   mmlib_dec_cmd_buffer buffer = {
      .buffers = buffers,
      .num_refs = cmd->num_refs,
      .ref_id = cmd->ref_id,
      .cur_id = cmd->cur_id,
   };

   buffers[buffer.num_buffers++] = (mmlib_dec_buffer){
      .buffer_type = MMLIB_DEC_COMMAND_BUFFER,
      .buffer = &cmd->cmd_buffer,
      .cpu_ptr = cmd->cmd_buffer,
   };

   /* MMLIB: This should not be required */
   memset(cmd->cmd_buffer, 0, cmd_size.cmd_size);

   buffers[buffer.num_buffers++] = (mmlib_dec_buffer){
      .buffer_type = MMLIB_DEC_BITSTREAM_BUFFER,
      .buffer = &cmd->bitstream_va,
      .gpu_address.addr = cmd->bitstream_va,
   };

   if (cmd->session_va) {
      buffers[buffer.num_buffers++] = (mmlib_dec_buffer){
         .buffer_type = MMLIB_DEC_SESSION_BUFFER,
         .buffer = &cmd->session_va,
         .gpu_address.addr = cmd->session_va,
      };
   }

   if (cmd->embedded_va) {
      buffers[buffer.num_buffers++] = (mmlib_dec_buffer){
         .buffer_type = MMLIB_DEC_EMBEDDED_BUFFER,
         .buffer = &cmd->embedded_va,
         .cpu_ptr = cmd->embedded_ptr,
         .gpu_address.addr = cmd->embedded_va,
      };
   }

   uint8_t ref_ids[AC_VIDEO_DEC_MAX_REFS];
   mmlib_surface_info ref_surfaces[AC_VIDEO_DEC_MAX_REFS];
   buffer.ref_surfaces = ref_surfaces;

   if (cmd->tier == AC_VIDEO_DEC_TIER1) {
      fill_surface(&cmd->ref_surfaces[0], &buffer.cur_surface);
      buffer.dpb_size = cmd->ref_surfaces[0].size;
   } else if (cmd->tier >= AC_VIDEO_DEC_TIER2) {
      uint32_t *ref_id_list = NULL;
      uint32_t ref_id_size = 0;

      switch (dec->param.codec) {
      case AC_VIDEO_CODEC_AVC:
         ref_id_list = cmd->codec_param.avc.ref_frame_id_list;
         ref_id_size = MIN2(cmd->codec_param.avc.max_num_ref_frames, MMLIB_DEC_H264_MAX_NUM_REF_PICS);
         break;
      case AC_VIDEO_CODEC_HEVC:
         ref_id_list = cmd->codec_param.hevc.ref_pic_id_list;
         ref_id_size = MIN2(cmd->codec_param.hevc.sps_max_dec_pic_buffering_minus1 + 1, MMLIB_DEC_H265_MAX_NUM_REF_PICS);
         break;
      case AC_VIDEO_CODEC_VP9:
         ref_id_list = cmd->codec_param.vp9.ref_frame_id_list;
         ref_id_size = 8;
         break;
      case AC_VIDEO_CODEC_AV1:
         ref_id_list = cmd->codec_param.av1.ref_frame_id_list;
         ref_id_size = 8;
         break;
      default:
         break;
      }

      for (unsigned i = 0; i < ref_id_size; i++) {
         ref_ids[i] = 0xff;
         for (unsigned j = 0; j < cmd->num_refs; j++) {
            if (cmd->ref_id[j] == ref_id_list[i]) {
               fill_surface(&cmd->ref_surfaces[j], &ref_surfaces[i]);
               ref_ids[i] = cmd->ref_id[j];
               break;
            }
         }
      }
      buffer.ref_id = ref_ids;
      buffer.num_refs = ref_id_size;

      if (cmd->tier == AC_VIDEO_DEC_TIER2) {
         cmd->num_refs--;
         fill_surface(&cmd->ref_surfaces[cmd->num_refs], &buffer.cur_surface);
      }
   }

   fill_surface(&cmd->decode_surface, &buffer.decode_surface);

   status = d->ctx.dec.pfn_build_decode_cmd(d->decoder, cmd_param, &buffer);
   if (status != MMLIB_STATUS_OK)
      return status;

   cmd->out.cmd_dw = cmd_size.cmd_size / 4;
   return status;
}

static mmlib_decode_type
to_mmlib_codec(enum ac_video_codec codec)
{
   switch (codec) {
   case AC_VIDEO_CODEC_AVC:
      return MMLIB_DECODE_TYPE_H264;
   case AC_VIDEO_CODEC_HEVC:
      return MMLIB_DECODE_TYPE_HEVC;
   case AC_VIDEO_CODEC_VP9:
      return MMLIB_DECODE_TYPE_VP9;
   case AC_VIDEO_CODEC_AV1:
      return MMLIB_DECODE_TYPE_AV1;
   case AC_VIDEO_CODEC_MJPEG:
      return MMLIB_DECODE_TYPE_MJPEG;
   default:
      UNREACHABLE("unsupported codec");
   }
}

void
ac_mmlib_dec_dpb_extent(struct ac_mmlib *mmlib, const struct radeon_info *info,
                        struct ac_video_dec_session_param *param,
                        uint32_t *width, uint32_t *height)
{
   mmlib_dec_session_param session_param = {
      .max_extent = {
         .width = *width,
         .height = *height,
      },
      .codec = to_mmlib_codec(param->codec),
      .sub_sample = (mmlib_video_subsample)param->sub_sample,
      .max_bit_depth = param->max_bit_depth,
      .max_num_ref = param->max_num_ref,
   };
   mmlib_dec_image_requirements reqs;
   if (mmlib->nve_dec.dec.pfn_get_ref_requirement(mmlib->nve_dec.handle, session_param, &reqs) == MMLIB_STATUS_OK) {
      *width = reqs.max_extent.width;
      *height = reqs.max_extent.height;
   }
}

struct ac_video_dec *
ac_mmlib_create_video_decoder(struct ac_mmlib *mmlib, const struct radeon_info *info,
                              struct ac_video_dec_session_param *param)
{
   enum amd_ip_type ip_type;
   mmlib_status status;

   struct ac_mmlib_decoder *dec = CALLOC_STRUCT(ac_mmlib_decoder);
   if (!dec)
      return NULL;

   ip_type = param->codec == AC_VIDEO_CODEC_MJPEG ? AMD_IP_NVE_JPEG : AMD_IP_NVE_DEC;
   dec->ctx = param->codec == AC_VIDEO_CODEC_MJPEG ? mmlib->nve_jpeg : mmlib->nve_dec;

   if (!(dec->ctx.supported_queue & MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_DECODE))
      goto error;

   dec->codec = to_mmlib_codec(param->codec);
   dec->base.ip_type = ip_type;
   dec->base.param = *param;
   dec->base.destroy = mmlib_dec_destroy;
   dec->base.build_create_cmd = mmlib_dec_build_create_cmd;
   dec->base.build_decode_cmd = mmlib_dec_build_decode_cmd;

   mmlib_dec_session_param session_param = {
      .max_extent = {
         .width = param->max_width,
         .height = param->max_height,
      },
      .codec = dec->codec,
      .sub_sample = (mmlib_video_subsample)param->sub_sample,
      .max_bit_depth = param->max_bit_depth,
      .max_num_ref = param->max_num_ref,
   };

   status = dec->ctx.dec.pfn_create_decoder(dec->ctx.handle, session_param, &dec->decoder);
   if (status != MMLIB_STATUS_OK)
      goto error;

   mmlib_dec_buffer_requirements reqs;
   status = dec->ctx.dec.pfn_get_decoder_buffer_requirement(dec->ctx.handle, session_param, &reqs);
   if (status != MMLIB_STATUS_OK)
      goto error;

   dec->base.session_size = reqs.size;

   if (reqs.cpu_access)
      dec->base.init_session_buf = mmlib_dec_init_session_buf;

   mmlib_cmd_size cmd_size;
   status = dec->ctx.dec.pfn_get_create_cmd_size(dec->decoder, &cmd_size);
   if (status != MMLIB_STATUS_OK)
      goto error;

   dec->base.max_create_cmd_dw = cmd_size.cmd_size / 4;

   /* Get maximum sizes */
   mmlib_dec_cmd_param cmd_param = {
      .codec = dec->codec,
      .dpb_config = {
         .dynamic_dpb_tier1 = 1,
         .dynamic_dpb_tier2 = 1,
         .dynamic_dpb_tier3 = 1,
      },
   };
   status = dec->ctx.dec.pfn_get_decode_cmd_size(dec->decoder, cmd_param, &cmd_size);
   if (status != MMLIB_STATUS_OK)
      goto error;

   dec->base.max_decode_cmd_dw = cmd_size.cmd_size / 4;
   dec->base.embedded_size = cmd_size.embedded_size;
   dec->base.tiers = param->codec == AC_VIDEO_CODEC_MJPEG ? AC_VIDEO_DEC_TIER0 : AC_VIDEO_DEC_TIER2;

   return &dec->base;

error:
   mmlib_dec_destroy(&dec->base);
   return NULL;
}
