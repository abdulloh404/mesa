/*
 * Copyright © 2026 Collabora Ltd.
 * Copyright © 2026 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#include "vk_meta.h"
#include "vk_format.h"
#include "vk_buffer.h"
#include "util/format_rgb9e5.h"

#include "pvr_buffer.h"
#include "pvr_cmd_buffer.h"
#include "pvr_device.h"
#include "pvr_entrypoints.h"
#include "pvr_image.h"
#include "pvr_pass.h"

struct pvr_compute_save_ctx {
   struct pvr_descriptor_state desc_state;
   const struct pvr_compute_pipeline *pipeline;
};

static void pvr_meta_compute_start(struct pvr_cmd_buffer *cmdbuf,
                                   struct pvr_compute_save_ctx *save_ctx)
{
   memcpy(&save_ctx->desc_state, &cmdbuf->state.compute_desc_state, sizeof(struct pvr_descriptor_state));
   save_ctx->pipeline = cmdbuf->state.compute_pipeline;

   cmdbuf->state.compute_pipeline = NULL;
   cmdbuf->state.dirty.compute_desc_dirty = true;
   cmdbuf->state.dirty.compute_pipeline_binding = true;
}

static void pvr_meta_compute_end(struct pvr_cmd_buffer *cmdbuf,
                                 const struct pvr_compute_save_ctx *save_ctx)
{
   memcpy(&cmdbuf->state.compute_desc_state, &save_ctx->desc_state, sizeof(struct pvr_descriptor_state));
   cmdbuf->state.compute_pipeline = save_ctx->pipeline;
   cmdbuf->state.dirty.compute_desc_dirty = true;
   cmdbuf->state.dirty.compute_pipeline_binding = true;
}

struct pvr_gfx_save_ctx {
   struct vk_dynamic_graphics_state dynamic;
   struct util_dynarray scissor_array;
   struct pvr_scissor_words scissor_words;
   struct pvr_cmd_buffer_state pvr_state;
};

static void pvr_meta_gfx_start(struct pvr_cmd_buffer *cmdbuf,
                               struct pvr_gfx_save_ctx *save_ctx)
{
   save_ctx->dynamic = cmdbuf->vk.dynamic_graphics_state;
   save_ctx->pvr_state = cmdbuf->state;
   save_ctx->scissor_array = cmdbuf->scissor_array;
   save_ctx->scissor_words = cmdbuf->scissor_words;
   cmdbuf->scissor_array = UTIL_DYNARRAY_INIT;
   cmdbuf->in_meta = true;
}

static void pvr_meta_gfx_end(struct pvr_cmd_buffer *cmdbuf,
                             const struct pvr_gfx_save_ctx *save_ctx)
{
   cmdbuf->vk.dynamic_graphics_state = save_ctx->dynamic;
   cmdbuf->state = save_ctx->pvr_state;

   util_dynarray_fini(&cmdbuf->scissor_array);
   cmdbuf->scissor_array = save_ctx->scissor_array;
   cmdbuf->scissor_words = save_ctx->scissor_words;

   /* these are probably overkill? but better safe than sorry */
   cmdbuf->state.dirty.gfx_desc_dirty = true;
   cmdbuf->state.dirty.gfx_pipeline_binding = true;
   cmdbuf->state.dirty.vertex_bindings = true;
   cmdbuf->state.dirty.index_buffer_binding = true;
   cmdbuf->state.dirty.vertex_descriptors = true;
   cmdbuf->state.dirty.fragment_descriptors = true;

   cmdbuf->in_meta = false;
}

/* device may be useful if we implement a more sophisticated strategy,
 *  but for now it's unused
 */
static bool copy_to_image_use_gfx_pipeline(UNUSED struct pvr_device *device,
                                           struct pvr_image *dst_img)
{
#if 1
   return false;
#else
   if (0 == pvr_arch_get_pbe_accum_format(dst_img->vk.format))
      return false;
   return true;
#endif
}

static inline struct vk_meta_copy_image_properties
pvr_vk_get_image_properties(struct pvr_image *img)
{
   struct vk_meta_copy_image_properties props = { .tile_size = { 16, 16, 1 } };

   /* TODO: no idea if this is correct! */
   if (!vk_format_is_depth_or_stencil(img->vk.format)) {
      enum pipe_format pfmt = vk_format_to_pipe_format(img->vk.format);
      unsigned blk_sz = util_format_get_blocksize(pfmt);
      switch(blk_sz) {
      case 1:
         props.color.view_format = VK_FORMAT_R8_UINT;
         break;
      case 2:
         props.color.view_format = VK_FORMAT_R16_UINT;
         break;
      case 3:
         props.color.view_format = VK_FORMAT_R8G8B8_UINT;
         break;
      case 4:
         props.color.view_format = VK_FORMAT_R32_UINT;
         break;
      case 6:
         props.color.view_format = VK_FORMAT_R16G16B16_UINT;
         break;
      case 8:
         props.color.view_format = VK_FORMAT_R16G16B16A16_UINT;
         break;
      case 12:
         props.color.view_format = VK_FORMAT_R32G32B32_UINT;
         break;
      case 16:
         props.color.view_format = VK_FORMAT_R32G32B32A32_UINT;
         break;
      default:
         props.color.view_format = img->vk.format;
         break;
      }
   } else {
      switch (img->vk.format) {
      case VK_FORMAT_D16_UNORM:
         props.depth.view_format = VK_FORMAT_R16_UINT;
         props.depth.component_mask = BITFIELD_BIT(0);
         break;
      case VK_FORMAT_X8_D24_UNORM_PACK32:
         props.depth.view_format = VK_FORMAT_R8G8B8A8_UINT;
         props.depth.component_mask = BITFIELD_MASK(3);
         break;
      case VK_FORMAT_D24_UNORM_S8_UINT:
         props.depth.view_format = VK_FORMAT_R8G8B8A8_UINT;
         props.depth.component_mask = BITFIELD_MASK(3);
         props.stencil.view_format = props.depth.view_format;
         props.stencil.component_mask = BITFIELD_BIT(3);
         break;
      case VK_FORMAT_D32_SFLOAT:
         props.depth.view_format = VK_FORMAT_R32_UINT;
         props.depth.component_mask = BITFIELD_BIT(0);
         break;
      case VK_FORMAT_S8_UINT:
         props.stencil.view_format = VK_FORMAT_R8_UINT;
         props.stencil.component_mask = BITFIELD_MASK(1);
         break;
      case VK_FORMAT_D32_SFLOAT_S8_UINT:
         props.depth.view_format = VK_FORMAT_R32G32_UINT;
         props.depth.component_mask = BITFIELD_BIT(0);
         props.stencil.view_format = VK_FORMAT_R32G32_UINT;
         props.stencil.component_mask = BITFIELD_BIT(1);
         break;
      default:
         UNREACHABLE("Invalid ZS format");
      }
   }

   return props;
}

void PVR_PER_ARCH(CmdBlitImage2)(VkCommandBuffer commandBuffer,
                                 const VkBlitImageInfo2 *pBlitImageInfo)
{
#if 1 /* FIXME: needs push descriptor sets */
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   struct pvr_device *device = cmd_buffer->device;
   struct pvr_gfx_save_ctx save = { 0 };

   pvr_meta_gfx_start(cmd_buffer, &save);
   vk_meta_blit_image2(&cmd_buffer->vk, &device->meta, pBlitImageInfo);
   pvr_meta_gfx_end(cmd_buffer, &save);
#else
   pvr_rogue_nometa_CmdBlitImage2(commandBuffer, pBlitImageInfo);
#endif
}

void PVR_PER_ARCH(CmdResolveImage2)(VkCommandBuffer commandBuffer,
                                    const VkResolveImageInfo2 *pResolveImageInfo)
{
#if 1 /* FIXME: needs push descriptor sets */
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   struct pvr_device *device = cmd_buffer->device;
   struct pvr_gfx_save_ctx save = { 0 };

   pvr_meta_gfx_start(cmd_buffer, &save);
   vk_meta_resolve_image2(&cmd_buffer->vk, &device->meta, pResolveImageInfo);
   pvr_meta_gfx_end(cmd_buffer, &save);
#else
   pvr_rogue_nometa_CmdResolveImage2(commandBuffer, pResolveImageInfo);
#endif
}

static void pvr_init_rendering_info(struct vk_meta_rendering_info *rendering_info,
                                    const struct pvr_cmd_buffer *cmd_buffer)
{
   const struct pvr_cmd_buffer_state *state = &cmd_buffer->state;
   struct pvr_sub_cmd *sub_cmd = state->current_sub_cmd;
   unsigned nr_samples = state->render_pass_info.sample_count;
   unsigned attachment_count = 0;

   *rendering_info = (struct vk_meta_rendering_info){
      .samples = nr_samples,
      .view_mask = sub_cmd->gfx.view_mask,
      .depth_attachment_format = state->depth_format,
   };

   if (sub_cmd->is_dynamic_render) {
      struct pvr_dynamic_render_info *dr_info = state->render_pass_info.dr_info;

      for (uint32_t i = 0; i < dr_info->color_attachment_count; i++) {
         unsigned idx = dr_info->color_attachments[i].index_color;
         if (idx < 0) continue;
         rendering_info->color_attachment_formats[attachment_count] =
            dr_info->attachments[idx].vk_format;
         rendering_info->color_attachment_write_masks[attachment_count] =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
         attachment_count++;
      }
   } else {
      const struct pvr_render_pass *pass =
         cmd_buffer->state.render_pass_info.pass;
      assert(pass != NULL);

      const struct pvr_render_pass_info *pass_info =
         &cmd_buffer->state.render_pass_info;
      const struct pvr_renderpass_hwsetup_subpass *hw_pass =
         pvr_arch_get_hw_subpass(pass, pass_info->subpass_idx);

      struct pvr_render_subpass *sub_pass = &pass->subpasses[hw_pass->index];

      rendering_info->color_attachment_count = sub_pass->color_count;
      rendering_info->samples = sub_pass->sample_count;

      for (uint32_t i = 0; i < sub_pass->color_count; i++) {
         int idx = sub_pass->color_attachments[i];
         if (idx < 0) continue;
         rendering_info->color_attachment_formats[attachment_count] =
            pass->attachments[idx].vk_format;
         rendering_info->color_attachment_write_masks[attachment_count] =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
         attachment_count++;
      }
   }
   rendering_info->color_attachment_count = attachment_count;
   if (rendering_info->samples == 0)
      rendering_info->samples = 1;
}

void PVR_PER_ARCH(CmdClearAttachments)(VkCommandBuffer commandBuffer,
                                       uint32_t attachmentCount,
                                       const VkClearAttachment *pAttachments,
                                       uint32_t rectCount,
                                       const VkClearRect *pRects)
{
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   struct pvr_device *device = cmd_buffer->device;
   struct pvr_gfx_save_ctx save = { 0 };

   struct vk_meta_rendering_info rendering_info;
   pvr_init_rendering_info(&rendering_info, cmd_buffer);

   if (rendering_info.view_mask == 1) {
      for (unsigned i = 0; i < rectCount; i++) {
         if (pRects[i].baseArrayLayer > 0 || pRects[i].layerCount > 1) {
            rendering_info.view_mask = 0;
            break;
         }
      }
   }
   pvr_meta_gfx_start(cmd_buffer, &save);
   vk_meta_clear_attachments(&cmd_buffer->vk, &device->meta, &rendering_info,
                             attachmentCount, pAttachments,
                             rectCount, pRects);
   pvr_meta_gfx_end(cmd_buffer, &save);
}

void PVR_PER_ARCH(CmdClearDepthStencilImage)(
   VkCommandBuffer commandBuffer,
   VkImage image,
   VkImageLayout imageLayout,
   const VkClearDepthStencilValue *pDepthStencil,
   uint32_t rangeCount,
   const VkImageSubresourceRange *pRanges)
{
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   VK_FROM_HANDLE(pvr_image, img, image);
   struct pvr_device *device = cmd_buffer->device;
   struct pvr_gfx_save_ctx save = { 0 };

   pvr_meta_gfx_start(cmd_buffer, &save);
   vk_meta_clear_depth_stencil_image(&cmd_buffer->vk,
                                     &device->meta,
                                     &img->vk,
                                     imageLayout,
                                     pDepthStencil,
                                     rangeCount,
                                     pRanges);
   pvr_meta_gfx_end(cmd_buffer, &save);
}

void PVR_PER_ARCH(CmdClearColorImage)(VkCommandBuffer commandBuffer,
                                      VkImage image,
                                      VkImageLayout imageLayout,
                                      const VkClearColorValue *pColor,
                                      uint32_t rangeCount,
                                      const VkImageSubresourceRange *pRanges)
{
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   VK_FROM_HANDLE(pvr_image, img, image);
   struct pvr_device *device = cmd_buffer->device;
   struct pvr_gfx_save_ctx save = { 0 };
   VkClearColorValue newColor;
   VkFormat fmt = img->vk.format;

   switch (fmt) {
   case VK_FORMAT_E5B9G9R9_UFLOAT_PACK32:
      newColor.uint32[0] = float3_to_rgb9e5(&pColor->float32[0]);
      pColor = &newColor;
      fmt = VK_FORMAT_R32_UINT;
      break;
   default:
      break;
   }
   pvr_meta_gfx_start(cmd_buffer, &save);
   vk_meta_clear_color_image(&cmd_buffer->vk,
                             &device->meta,
                             &img->vk,
                             imageLayout,
                             fmt,
                             pColor,
                             rangeCount,
                             pRanges);
   pvr_meta_gfx_end(cmd_buffer, &save);
}

void PVR_PER_ARCH(CmdCopyBuffer2)(VkCommandBuffer commandBuffer,
                                  const VkCopyBufferInfo2 *pCopyBufferInfo)
{
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   VK_FROM_HANDLE(pvr_buffer, src_buf, pCopyBufferInfo->srcBuffer);
   VK_FROM_HANDLE(pvr_buffer, dst_buf, pCopyBufferInfo->dstBuffer);
   struct pvr_device *device = cmd_buffer->device;
   struct pvr_compute_save_ctx save = { 0 };

   if (!src_buf->vk.device_address)
      src_buf->vk.device_address = src_buf->dev_addr.addr;
   if (!dst_buf->vk.device_address)
      dst_buf->vk.device_address = dst_buf->dev_addr.addr;

   pvr_meta_compute_start(cmd_buffer, &save);
   vk_meta_copy_buffer(&cmd_buffer->vk, &device->meta, pCopyBufferInfo);
   pvr_meta_compute_end(cmd_buffer, &save);
}

void PVR_PER_ARCH(CmdCopyBufferToImage2)(
   VkCommandBuffer commandBuffer,
   const VkCopyBufferToImageInfo2 *pCopyBufferToImageInfo)
{
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   struct pvr_device *device = cmd_buffer->device;
   VK_FROM_HANDLE(pvr_image, img, pCopyBufferToImageInfo->dstImage);
   VK_FROM_HANDLE(pvr_buffer, buf, pCopyBufferToImageInfo->srcBuffer);

   const bool use_gfx_pipeline = copy_to_image_use_gfx_pipeline(device, img);
   struct vk_meta_copy_image_properties img_props =
      pvr_vk_get_image_properties(img);

   if (!buf->vk.device_address)
      buf->vk.device_address = buf->dev_addr.addr;

   if (use_gfx_pipeline) {
      struct pvr_gfx_save_ctx save = { 0 };

      pvr_meta_gfx_start(cmd_buffer, &save);
      vk_meta_copy_buffer_to_image(&cmd_buffer->vk,
                                   &device->meta,
                                   pCopyBufferToImageInfo,
                                   &img_props,
                                   VK_PIPELINE_BIND_POINT_GRAPHICS);
      pvr_meta_gfx_end(cmd_buffer, &save);
   } else {
      struct pvr_compute_save_ctx save = { 0 };

      pvr_meta_compute_start(cmd_buffer, &save);
      vk_meta_copy_buffer_to_image(&cmd_buffer->vk,
                                   &device->meta,
                                   pCopyBufferToImageInfo,
                                   &img_props,
                                   VK_PIPELINE_BIND_POINT_COMPUTE);
      pvr_meta_compute_end(cmd_buffer, &save);
   }
}

void PVR_PER_ARCH(CmdCopyImageToBuffer2)(
   VkCommandBuffer commandBuffer,
   const VkCopyImageToBufferInfo2 *pCopyImageToBufferInfo)
{
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   struct pvr_device *device = cmd_buffer->device;
   VK_FROM_HANDLE(pvr_image, img, pCopyImageToBufferInfo->srcImage);
   VK_FROM_HANDLE(pvr_buffer, buf, pCopyImageToBufferInfo->dstBuffer);

   struct vk_meta_copy_image_properties img_props =
      pvr_vk_get_image_properties(img);
   struct pvr_compute_save_ctx save = { 0 };

   if (!buf->vk.device_address)
      buf->vk.device_address = buf->dev_addr.addr;

   pvr_meta_compute_start(cmd_buffer, &save);
   vk_meta_copy_image_to_buffer(&cmd_buffer->vk,
                                &device->meta,
                                pCopyImageToBufferInfo,
                                &img_props);
   pvr_meta_compute_end(cmd_buffer, &save);
}

void PVR_PER_ARCH(CmdFillBuffer)(VkCommandBuffer commandBuffer,
                                 VkBuffer dstBuffer,
                                 VkDeviceSize dstOffset,
                                 VkDeviceSize fillSize,
                                 uint32_t data)
{
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   VK_FROM_HANDLE(pvr_buffer, buf, dstBuffer);
   struct pvr_device *device = cmd_buffer->device;
   struct pvr_compute_save_ctx save = { 0 };

   if (!buf->vk.device_address)
      buf->vk.device_address = buf->dev_addr.addr;

   pvr_meta_compute_start(cmd_buffer, &save);

   VK_FROM_HANDLE(vk_buffer, buffer, dstBuffer);

   VkDeviceAddressRangeKHR addr_range =
      vk_device_address_range(buffer, dstOffset, fillSize);

   /* From the Vulkan spec:
    *
    *    "size is the number of bytes to fill, and must be either a multiple
    *    of 4, or VK_WHOLE_SIZE to fill the range from offset to the end of
    *    the buffer. If VK_WHOLE_SIZE is used and the remaining size of the
    *    buffer is not a multiple of 4, then the nearest smaller multiple is
    *    used."
    */
   addr_range.size &= ~3ull;

   vk_meta_fill_memory(&cmd_buffer->vk,
                       &device->meta,
                       &addr_range,
                       buffer->address_flags,
                       data);
   pvr_meta_compute_end(cmd_buffer, &save);
}

void PVR_PER_ARCH(CmdUpdateBuffer)(VkCommandBuffer commandBuffer,
                                   VkBuffer dstBuffer,
                                   VkDeviceSize dstOffset,
                                   VkDeviceSize dataSize,
                                   const void *pData)
{
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   VK_FROM_HANDLE(pvr_buffer, buf, dstBuffer);
   struct pvr_device *device = cmd_buffer->device;
   struct pvr_compute_save_ctx save = { 0 };

   if (!buf->vk.device_address)
      buf->vk.device_address = buf->dev_addr.addr;

   pvr_meta_compute_start(cmd_buffer, &save);
   vk_meta_update_buffer(&cmd_buffer->vk, &device->meta, dstBuffer,
                         dstOffset, dataSize, pData);
   pvr_meta_compute_end(cmd_buffer, &save);
}

void PVR_PER_ARCH(CmdCopyImage2)(VkCommandBuffer commandBuffer,
                                 const VkCopyImageInfo2 *pCopyImageInfo)
{
   VK_FROM_HANDLE(pvr_cmd_buffer, cmd_buffer, commandBuffer);
   struct pvr_device *device = cmd_buffer->device;
   VK_FROM_HANDLE(pvr_image, src_img, pCopyImageInfo->srcImage);
   VK_FROM_HANDLE(pvr_image, dst_img, pCopyImageInfo->dstImage);

   const bool use_gfx_pipeline = copy_to_image_use_gfx_pipeline(device, dst_img);
   struct vk_meta_copy_image_properties dst_img_props =
      pvr_vk_get_image_properties(dst_img);
   struct vk_meta_copy_image_properties src_img_props =
      pvr_vk_get_image_properties(src_img);

   if (use_gfx_pipeline) {
      struct pvr_gfx_save_ctx save = { 0 };

      pvr_meta_gfx_start(cmd_buffer, &save);
      vk_meta_copy_image(&cmd_buffer->vk,
                         &device->meta,
                         pCopyImageInfo,
                         &src_img_props,
                         &dst_img_props,
                         VK_PIPELINE_BIND_POINT_GRAPHICS);
      pvr_meta_gfx_end(cmd_buffer, &save);
   } else {
      struct pvr_compute_save_ctx save = { 0 };

      pvr_meta_compute_start(cmd_buffer, &save);
      vk_meta_copy_image(&cmd_buffer->vk,
                         &device->meta,
                         pCopyImageInfo,
                         &src_img_props,
                         &dst_img_props,
                         VK_PIPELINE_BIND_POINT_COMPUTE);
      pvr_meta_compute_end(cmd_buffer, &save);
   }
}
