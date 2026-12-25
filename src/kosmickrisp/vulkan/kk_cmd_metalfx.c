/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 */

/* MetalFX temporal upscaling for the game's DLSS option, through our NGX
 * stand-in (tools/ngxcore). winevulkan has no way to pass a private command, so
 * the stand-in calls vkCmdPushConstants with a magic layout and a struct of
 * image handles and frame values. Only with MESA_KK_MFX=1. */

#include "kk_cmd_buffer.h"
#include "kk_device.h"
#include "kk_image.h"

#include "kosmickrisp/bridge/mtl_bridge.h"
#include "kosmickrisp/bridge/mtl_metalfx.h"
#include "kosmickrisp/bridge/mtl_sync.h"

#undef MESA_LOG_TAG
#define MESA_LOG_TAG "kk-metalfx"
#include "util/log.h"
#include "util/macros.h"
#include "util/u_atomic.h"
#include "util/u_debug.h"

#define KK_MFX_LAYOUT 0x4D564B4D46583100ull /* "MVKMFX1" */
#define KK_MFX_MAGIC  0x3158464Du           /* "MFX1" */
#define KK_MFX_FLAG_DEPTH_INVERTED 8u

/* Same layout as MVKMetalFXScaleInfo and mfx_info in tools/ngxcore/ngxcore.c.
 * Note: sharpness is ignored (MetalFX temporal scaler has no sharpness
 * control); flags currently only uses bit 3 (KK_MFX_FLAG_DEPTH_INVERTED);
 * out_width/out_height are checked against the output texture extent. */
struct kk_mfx_info {
   uint32_t magic;
   uint32_t size;
   uint64_t color;
   uint64_t output;
   uint64_t depth;
   uint64_t motion;
   uint32_t in_width, in_height, out_width, out_height;
   float jitter_x, jitter_y, mv_scale_x, mv_scale_y;
   uint32_t reset, flags;
   float sharpness, pre_exposure;
};

static_assert(sizeof(struct kk_mfx_info) == 88,
              "kk_mfx_info must stay 88 bytes (matches tools/ngxcore/ngxcore.c)");

static struct kk_image *
kk_mfx_image(uint64_t handle)
{
   struct kk_image *image = kk_image_from_handle((VkImage)(uintptr_t)handle);
   return image && image->plane_count == 1 && image->planes[0].mtl_handle
             ? image
             : NULL;
}

static uint32_t
kk_mfx_content(uint32_t requested, uint32_t full)
{
   return requested && requested < full ? requested : full;
}

static bool
kk_cmd_metalfx_intercept(struct kk_cmd_buffer *cmd,
                         const VkPushConstantsInfoKHR *push)
{
   struct kk_device *dev = kk_cmd_buffer_device(cmd);
   if (likely(!dev->mfx.enabled))
      return false;

   const struct kk_mfx_info *info = push->pValues;
   if ((uint64_t)(uintptr_t)push->layout != KK_MFX_LAYOUT ||
       push->size != sizeof(*info) || !info || info->magic != KK_MFX_MAGIC)
      return false;

   /* From here it's ours, whether or not it can run. */
   if (cmd->vk.level != VK_COMMAND_BUFFER_LEVEL_PRIMARY) {
      mesa_logw_once("secondary command buffer, no scaling");
      return true;
   }

   if (!cmd->one_time_submit) {
      mesa_logw_once("non-one-time-submit command buffer; resubmission will not re-scale");
   }

   struct kk_image *color = kk_mfx_image(info->color);
   struct kk_image *depth = kk_mfx_image(info->depth);
   struct kk_image *motion = kk_mfx_image(info->motion);
   struct kk_image *output = kk_mfx_image(info->output);
   if (!color || !depth || !motion || !output) {
      mesa_logw_once("missing image, no scaling");
      return true;
   }

   simple_mtx_lock(&dev->mfx.lock);
   if (!dev->mfx.fence)
      dev->mfx.fence = mtl_new_fence(dev->mtl_handle);
   const unsigned n = ++dev->mfx.encodes;

   /* MetalFX's encoders aren't in KK's order, so bracket them with non-empty
    * compute encoders. Before: write 4-byte scratch, update the fence MetalFX
    * waits on, and end the encoder (also ending any render pass in progress). */
   struct kk_ptr pre_scratch = kk_pool_alloc(cmd, 4, 4);
   if (pre_scratch.gpu)
      kk_cmd_write(cmd, (struct libkk_imm_write){pre_scratch.gpu, 0});
   mtl_update_fence(cs_get_compute(cmd), dev->mfx.fence, MTL_STAGE_ALL);
   cs_end(cmd);

   const struct mtl_metalfx_params params = {
      .color = color->planes[0].mtl_handle,
      .depth = depth->planes[0].mtl_handle,
      .motion = motion->planes[0].mtl_handle,
      .output = output->planes[0].mtl_handle,
      .content_width = kk_mfx_content(info->in_width, color->vk.extent.width),
      .content_height = kk_mfx_content(info->in_height, color->vk.extent.height),
      .out_width = info->out_width,
      .out_height = info->out_height,
      .jitter_x = info->jitter_x,
      .jitter_y = info->jitter_y,
      .motion_scale_x = info->mv_scale_x,
      .motion_scale_y = info->mv_scale_y,
      .pre_exposure = info->pre_exposure > 0.0f ? info->pre_exposure : 1.0f,
      .reset = info->reset != 0,
      .depth_reversed = (info->flags & KK_MFX_FLAG_DEPTH_INVERTED) != 0,
   };
   const bool encoded = mtl_metalfx_temporal_encode(
      &dev->mfx.cache, dev->mtl_handle, dev->mtl_compiler_handle,
      cmd->metal.cmd_buf, dev->mfx.fence, &params, n, dev->mfx.log);
   simple_mtx_unlock(&dev->mfx.lock);

   /* After: wait for MetalFX, write 4-byte scratch so the encoder is non-empty,
    * and end the encoder so its barrier holds back the game's next work. */
   if (encoded) {
      mtl_wait_for_fence(cs_get_compute(cmd), dev->mfx.fence, MTL_STAGE_ALL);
      struct kk_ptr post_scratch = kk_pool_alloc(cmd, 4, 4);
      if (post_scratch.gpu)
         kk_cmd_write(cmd, (struct libkk_imm_write){post_scratch.gpu, 0});
      cs_end(cmd);
   }
   return true;
}

/* The trampoline also enqueues the command for replay (not one-time-submit)
 * and for secondaries, and the enqueue takes a reference on the layout, which
 * here isn't an object. Intercept both v1 and v2 push-constant entry points in
 * the exposed dispatch table so magic calls never enter the enqueue path. */
static VKAPI_ATTR void VKAPI_CALL
kk_mfx_CmdPushConstants(VkCommandBuffer commandBuffer, VkPipelineLayout layout,
                        VkShaderStageFlags stageFlags, uint32_t offset,
                        uint32_t size, const void *pValues)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);
   struct kk_device *dev = kk_cmd_buffer_device(cmd);
   p_atomic_inc(&dev->mfx.push_v1_calls);
   if ((uint64_t)(uintptr_t)layout == KK_MFX_LAYOUT) {
      const VkPushConstantsInfoKHR info = {
         .sType = VK_STRUCTURE_TYPE_PUSH_CONSTANTS_INFO_KHR,
         .layout = layout,
         .stageFlags = stageFlags,
         .offset = offset,
         .size = size,
         .pValues = pValues,
      };
      if (kk_cmd_metalfx_intercept(cmd, &info))
         return;
   }
   dev->mfx.next_push_constants(commandBuffer, layout, stageFlags, offset, size,
                                pValues);
}

static VKAPI_ATTR void VKAPI_CALL
kk_mfx_CmdPushConstants2KHR(VkCommandBuffer commandBuffer,
                            const VkPushConstantsInfoKHR *pPushConstantsInfo)
{
   VK_FROM_HANDLE(kk_cmd_buffer, cmd, commandBuffer);
   struct kk_device *dev = kk_cmd_buffer_device(cmd);
   p_atomic_inc(&dev->mfx.push_v2_calls);
   if (pPushConstantsInfo &&
       (uint64_t)(uintptr_t)pPushConstantsInfo->layout == KK_MFX_LAYOUT &&
       kk_cmd_metalfx_intercept(cmd, pPushConstantsInfo))
      return;
   dev->mfx.next_push_constants2(commandBuffer, pPushConstantsInfo);
}

void
kk_device_metalfx_init(struct kk_device *dev)
{
   dev->mfx.enabled = debug_get_bool_option("MESA_KK_MFX", false);
   dev->mfx.log = debug_get_bool_option("MESA_KK_MFX_LOG", false);
   simple_mtx_init(&dev->mfx.lock, mtx_plain);
   if (dev->mfx.enabled) {
      dev->mfx.next_push_constants = dev->exposed_dispatch_table.CmdPushConstants;
      dev->exposed_dispatch_table.CmdPushConstants = kk_mfx_CmdPushConstants;
      dev->mfx.next_push_constants2 =
         dev->exposed_dispatch_table.CmdPushConstants2KHR;
      dev->exposed_dispatch_table.CmdPushConstants2KHR =
         kk_mfx_CmdPushConstants2KHR;
   }
}

void
kk_device_metalfx_finish(struct kk_device *dev)
{
   if (dev->mfx.log) {
      mesa_logi("device finish: encodes=%u push_v1_calls=%" PRIu64
                " push_v2_calls=%" PRIu64,
                dev->mfx.encodes,
                (uint64_t)p_atomic_read(&dev->mfx.push_v1_calls),
                (uint64_t)p_atomic_read(&dev->mfx.push_v2_calls));
   }
   mtl_metalfx_cache_destroy(&dev->mfx.cache);
   if (dev->mfx.fence)
      mtl_release(dev->mfx.fence);
   simple_mtx_destroy(&dev->mfx.lock);
}
