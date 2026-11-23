/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_mmlib.h"
#include "util/u_memory.h"
#include "mmlib_nve.h"
#include "mmlib_nve_dec.h"
#include "mmlib_nve_jpeg.h"

mmlib_pixel_format
ac_mmlib_pixel_format_from_pipe(enum pipe_format format)
{
#define FMT(x) case PIPE_FORMAT_##x: return MMLIB_PIXEL_FORMAT_##x
   switch (format) {
   FMT(R16G16B16A16_FLOAT);
   FMT(R16G16B16A16_UNORM);
   FMT(R16G16B16A16_UINT);
   FMT(R16G16B16A16_SNORM);
   FMT(R10G10B10A2_UNORM);
   FMT(R10G10B10A2_UINT);
   FMT(R11G11B10_FLOAT);
   FMT(B8G8R8A8_UNORM);
   FMT(B8G8R8X8_UNORM);
   FMT(R8G8B8A8_UNORM);
   FMT(R8G8B8A8_UINT);
   FMT(R8_UNORM);
   FMT(R8_UINT);
   FMT(R16_UNORM);
   FMT(R16_UINT);
   FMT(AYUV);
   FMT(Y410);
   FMT(Y416);
   FMT(NV12);
   FMT(P010);
   FMT(P016);
   FMT(Y210);
   FMT(Y216);
   case PIPE_FORMAT_Y8_U8V8_422_UNORM:
      return MMLIB_PIXEL_FORMAT_P208;
   case PIPE_FORMAT_Y16_U16V16_422_UNORM:
      return MMLIB_PIXEL_FORMAT_P216;
   case PIPE_FORMAT_YUYV:
      return MMLIB_PIXEL_FORMAT_YUY2;
   default:
      return MMLIB_PIXEL_FORMAT_UNKNOWN;
   }
#undef FMT
}

static void *
ac_mmlib_zalloc(void *allocator, _size_t size)
{
   return CALLOC(1, size);
}

static uint32
ac_mmlib_free(void *allocator, void *memory)
{
   FREE(memory);
   return 0;
}

static void
ac_mmlib_log(void *log_ctx, const char *fmt, ...)
{
   va_list ap;

   va_start(ap, fmt);
   vprintf(fmt, ap);
   va_end(ap);
}

struct ac_mmlib *
ac_mmlib_create(const struct radeon_info *info)
{
   mmlib_status status;
   struct ac_mmlib *mmlib = CALLOC_STRUCT(ac_mmlib);
   if (!mmlib)
      return NULL;

   if (info->video_caps.queue[AMD_IP_NVE_DEC].supported) {
      status = ac_mmlib_init_ctx(info, AMD_IP_NVE_DEC, &mmlib->nve_dec);
      if (status != MMLIB_STATUS_OK)
         goto err;
   }

   if (info->video_caps.queue[AMD_IP_NVE_JPEG].supported) {
      status = ac_mmlib_init_ctx(info, AMD_IP_NVE_JPEG, &mmlib->nve_jpeg);
      if (status != MMLIB_STATUS_OK)
         goto err;
   }

   if (info->video_caps.queue[AMD_IP_NVE_ENC].supported) {
      status = ac_mmlib_init_ctx(info, AMD_IP_NVE_ENC, &mmlib->nve_enc);
      if (status != MMLIB_STATUS_OK)
         goto err;
   }

   return mmlib;

err:
   ac_mmlib_destroy(mmlib);
   return NULL;
}

void
ac_mmlib_destroy(struct ac_mmlib *mmlib)
{
   if (mmlib->nve_dec.destroy_context)
      mmlib->nve_dec.destroy_context(mmlib->nve_dec.handle);
   if (mmlib->nve_jpeg.destroy_context)
      mmlib->nve_jpeg.destroy_context(mmlib->nve_jpeg.handle);
   if (mmlib->nve_enc.destroy_context)
      mmlib->nve_enc.destroy_context(mmlib->nve_enc.handle);
   FREE(mmlib);
}

static void
ac_mmlib_nve_dec_fill_func_table(mmlib_handle handle, mmlib_queue_type type, uint32 instance, void *pfn)
{
   mmlib_nve_dec_fill_func_table(handle, type, pfn);
}

static void
ac_mmlib_nve_jpeg_fill_func_table(mmlib_handle handle, mmlib_queue_type type, uint32 instance, void *pfn)
{
   mmlib_nve_jpeg_fill_func_table(handle, type, pfn);
}

mmlib_status
ac_mmlib_init_ctx(const struct radeon_info *info, enum amd_ip_type ip_type, struct ac_mmlib_ctx *ctx)
{
   mmlib_status (*create_context)(const mmlib_init_input *, mmlib_init_output *);
   mmlib_status (*destroy_context)(mmlib_handle);
   void (*fill_func_table)(mmlib_handle, mmlib_queue_type, uint32, void *);

   mmlib_init_input init_input = {
      .info.asic_family_id = info->family_id,
      .info.asic_revision_id = info->pci_rev_id,
      .info.asic_device_id = info->pci_id,
      .logger.log_ctx = (void *)info,
      .logger.pfn_mmlib_log = ac_mmlib_log,
      .allocator.alloc_ctx = (void *)info,
      .allocator.pfn_mmlib_zalloc = ac_mmlib_zalloc,
      .allocator.pfn_mmlib_free = ac_mmlib_free,
      .info.nve_hw_info = {
         .hardware_major_version = info->ip[ip_type].ver_major,
         .hardware_minor_version = info->ip[ip_type].ver_minor,
      },
   };

   if (ip_type == AMD_IP_NVE_DEC) {
      init_input.info.nve_hw_info.firmware_version = info->nve_dss_fw_version;
      create_context = mmlib_nve_dec_create_engine_context;
      destroy_context = mmlib_nve_dec_destroy_engine_context;
      fill_func_table = ac_mmlib_nve_dec_fill_func_table;
   } else if (ip_type == AMD_IP_NVE_JPEG) {
      init_input.info.nve_hw_info.firmware_version = info->nve_dss_fw_version;
      create_context = mmlib_nve_jpeg_create_engine_context;
      destroy_context = mmlib_nve_jpeg_destroy_engine_context;
      fill_func_table = ac_mmlib_nve_jpeg_fill_func_table;
   } else if (ip_type == AMD_IP_NVE_ENC) {
      init_input.info.nve_hw_info.firmware_version = info->nve_ess_fw_version;
      create_context = mmlib_nve_create_engine_context;
      destroy_context = mmlib_nve_destroy_engine_context;
      fill_func_table = mmlib_nve_fill_func_table;
   } else {
      return MMLIB_STATUS_UNSUPPORTED;
   }

   mmlib_init_output init_output;
   mmlib_status status = create_context(&init_input, &init_output);

   if (status == MMLIB_STATUS_OK) {
      ctx->handle = init_output.handle;
      ctx->destroy_context = destroy_context;
      ctx->supported_queue = init_output.supported_queue;
      if (ctx->supported_queue & MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_DECODE)
         fill_func_table(ctx->handle, MMLIB_QUEUE_TYPE_VIDEO_DECODE, 0, &ctx->dec);
      if (ctx->supported_queue & MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_ENCODE)
         fill_func_table(ctx->handle, MMLIB_QUEUE_TYPE_VIDEO_ENCODE, 0, &ctx->enc);
   }

   return status;
}
