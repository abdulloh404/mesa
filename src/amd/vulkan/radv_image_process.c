#include "radv_entrypoints.h"
#include "tools/radv_debug.h"
#include "radv_cmd_buffer.h"
#include "radv_cs.h"
#include "radv_image.h"
#include "radv_image_view.h"
#include "radv_image_process.h"
#include "util/u_memory.h"
#include "vk_util.h"

#include "lanczoslib/lanczos_adaptor.h"
#include "gmlib/tonemap_adaptor.h"

#define VPE_MAX_STREAMS         2
#define RADV_IP_LOG_INFO        0x1
#define RADV_IP_LOG_WARN        0x2
#define RADV_IP_LOG_DEBUG       0x4
#define RADV_IP_LOG_SETTINGS    0x8

#define IP_FASTLOAD_SIZE    2097152
#define IP_LUT_DIM          17
#define IP_LUTLF_DIM        33
#define IP_LUT_CPU_SIZE     (IP_LUT_DIM * IP_LUT_DIM * IP_LUT_DIM * 3 * sizeof(uint16_t))

#define VPE_MAX_GEOMETRIC_DOWNSCALE 4.f

/* use vk_alloc2 causes segmentation fault
 * disable it for now
 */
#define IF_USE_VK_ALLOC 0

#define RADV_IP_INFO(fmt, args...)                               \
   do {                                                          \
      if (ip_handle->log_bits & RADV_IP_LOG_INFO) {              \
         fprintf(stderr, "RADV_IP Info:     " fmt, ##args);      \
      }                                                          \
   } while (0)

#define RADV_IP_WARN(fmt, args...)                               \
   do {                                                          \
      if (ip_handle->log_bits & RADV_IP_LOG_WARN) {              \
         fprintf(stderr, "RADV_IP Warning:  " fmt, ##args);      \
      }                                                          \
   } while (0)

#define RADV_IP_DEBUG(fmt, args...)                              \
   do {                                                          \
      if (ip_handle->log_bits & RADV_IP_LOG_DEBUG) {             \
         fprintf(stderr, "RADV_IP Debug:    " fmt, ##args);      \
      }                                                          \
   } while (0)

#define RADV_IP_SETTINGS(fmt, args...)                           \
   do {                                                          \
      if (ip_handle->log_bits & RADV_IP_LOG_SETTINGS) {          \
         fprintf(stderr, "RADV_IP Settings: " fmt, ##args);      \
      }                                                          \
   } while (0)

#define RADV_IP_ERROR(fmt, args...)                              \
   do {                                                          \
         fprintf(stderr, "RADV_IP Error:    " fmt, ##args);      \
   } while (0)

/* Pre-defined color primaries of BT601, BT709, BT2020 */
static struct vpe_hdr_metadata Color_Primaries[] = {
                           /* RedX   RedY  GreenX GreenY BlueX  BlueY  WhiteX WhiteY minlum maxlum maxlig avglig*/
   [VPE_PRIMARIES_BT601]  = {31500, 17000, 15500, 29750,  7750,  3500, 15635, 16450,    10,   270,   1,    1},
   [VPE_PRIMARIES_BT709]  = {32000, 16500, 15000, 30000,  7500,  3000, 15635, 16450,    10,   270,   1,    1},
   [VPE_PRIMARIES_BT2020] = {34000, 16000, 13249, 34500,  7500,  3000, 15635, 16450,    10,  1100,   1,    1},
};

static void *
radv_vpe_zalloc(void* mem_ctx, size_t size)
{
#if IF_USE_VK_ALLOC
   const struct radv_device *device = (const struct radv_device *)mem_ctx;
   return vk_alloc2(&device->vk.alloc, NULL, size, 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
#else
   /* mem_ctx is optional for now */
   return CALLOC(1, size);
#endif
}

static void
radv_vpe_free(void* mem_ctx, void *ptr)
{
#if IF_USE_VK_ALLOC
   if (ptr != NULL) {
      const struct radv_device *device = (const struct radv_device *)mem_ctx;
      vk_free2(&device->vk.alloc, NULL, ptr);
   }
#else
   /* mem_ctx is optional for now */
   if (ptr != NULL) {
      FREE(ptr);
      ptr = NULL;
   }
#endif
}

static void
radv_vpe_log(void* log_ctx, const char* fmt, ...)
{
   /* log_ctx is optional for now */
   va_list args;

   va_start(args, fmt);
   vfprintf(stderr, fmt, args);
   va_end(args);
}

static void
radv_vpe_show_process_info(struct radv_image_process_handle* ip_handle,
                           const VkImageProcessInfoAMD* pImageProcessInfo)
{
   struct radv_image_view* src_iv;
   struct radv_image_view* dst_iv;
   struct radv_image* src_image;
   struct radv_image* dst_image;

   RADV_IP_DEBUG("Image Process receives info:\n");
   for (unsigned i = 0; i < pImageProcessInfo->srcCount; i++) {
      src_iv = radv_image_view_from_handle(pImageProcessInfo->pSrcPictureResources[i].imageViewBinding);
      if (!src_iv || !src_iv->image) {
         RADV_IP_ERROR("Cannot get source image [%d] resource\n", i);
         return;
      }
      src_image = src_iv->image;
      RADV_IP_DEBUG("Source Picture Resource %d:\n", i);
      RADV_IP_DEBUG("\tsrc offset = (%d, %d)\n", pImageProcessInfo->pSrcPictureResources[i].srcRect.offset.x, pImageProcessInfo->pSrcPictureResources[i].srcRect.offset.y);
      RADV_IP_DEBUG("\tsrc extent = (%d, %d)\n", pImageProcessInfo->pSrcPictureResources[i].srcRect.extent.width, pImageProcessInfo->pSrcPictureResources[i].srcRect.extent.height);
      RADV_IP_DEBUG("\tdst offset = (%d, %d)\n", pImageProcessInfo->pSrcPictureResources[i].displayRect.offset.x, pImageProcessInfo->pSrcPictureResources[i].displayRect.offset.y);
      RADV_IP_DEBUG("\tdst extent = (%d, %d)\n", pImageProcessInfo->pSrcPictureResources[i].displayRect.extent.width, pImageProcessInfo->pSrcPictureResources[i].displayRect.extent.height);
      RADV_IP_DEBUG("\tSource Image info:\n");
      RADV_IP_DEBUG("\t\tformat = %d\n", src_image->vk.format);
      RADV_IP_DEBUG("\t\tImage extent: w=%d, h=%d, d=%d\n", src_image->vk.extent.width, src_image->vk.extent.height, src_image->vk.extent.depth);
   }

   dst_iv = radv_image_view_from_handle(pImageProcessInfo->dstPictureResource.imageViewBinding);
   if (!dst_iv || !dst_iv->image) {
      RADV_IP_ERROR("Cannot get destination image resource\n");
      return;
   }
   dst_image = dst_iv->image;
   RADV_IP_DEBUG("Destination Picture Resource:\n");
   RADV_IP_DEBUG("\tframe offset = (%d, %d)\n", pImageProcessInfo->dstPictureResource.displayRect.offset.x, pImageProcessInfo->dstPictureResource.displayRect.offset.y);
   RADV_IP_DEBUG("\tframe extent = (%d, %d)\n", pImageProcessInfo->dstPictureResource.displayRect.extent.width, pImageProcessInfo->dstPictureResource.displayRect.extent.height);
   RADV_IP_DEBUG("\tview offset = (%d, %d)\n", pImageProcessInfo->dstPictureResource.displayRect.offset.x, pImageProcessInfo->dstPictureResource.displayRect.offset.y);
   RADV_IP_DEBUG("\tview extent = (%d, %d)\n", pImageProcessInfo->dstPictureResource.displayRect.extent.width, pImageProcessInfo->dstPictureResource.displayRect.extent.height);
   RADV_IP_DEBUG("\tDestination Image info:\n");
   RADV_IP_DEBUG("\t\tformat = %d\n", dst_image->vk.format);
   RADV_IP_DEBUG("\t\tImage extent: w=%d, h=%d, d=%d\n", dst_image->vk.extent.width, dst_image->vk.extent.height, dst_image->vk.extent.depth);
}

static enum ToneMapTransferFunction
map_gm_transfer_function(enum vpe_transfer_function tf)
{
   switch (tf) {
   case VPE_TF_G22:
   case VPE_TF_G24:
      return TMG_TF_G24;
   case VPE_TF_G10:
      return TMG_TF_Linear;
   case VPE_TF_PQ:
      return TMG_TF_PQ;
   case VPE_TF_HLG:
      return TMG_TF_HLG;
   case VPE_TF_SRGB:
      return TMG_TF_SRGB;
   case VPE_TF_BT709:
      return TMG_TF_BT709;
   case VPE_TF_PQ_NORMALIZED:
      return TMG_TF_NormalizedPQ;
   default:
      return TMG_TF_BT709;
   }
}

static enum ToneMapColorPrimaries
map_gm_primary(enum vpe_color_primaries pri)
{
   switch (pri) {
   case VPE_PRIMARIES_BT601:
      return TMG_CP_BT601;
   case VPE_PRIMARIES_BT709:
      return TMG_CP_BT709;
   case VPE_PRIMARIES_BT2020:
      return TMG_CP_BT2020;
   default:
      return TMG_CP_BT709;
   }
}

static bool
radv_ip_buffer_upload_alloc(struct radv_cmd_buffer *cmd_buffer, unsigned size, uint64_t *out_va, void **ptr)
{
   return radv_cmd_buffer_upload_alloc(cmd_buffer, size, 256, out_va, ptr);
}

static bool
is_yuv_format(enum vpe_surface_pixel_format format)
{
   switch (format) {
   case VPE_SURFACE_PIXEL_FORMAT_VIDEO_420_YCrCb:
      return true;
   default:
      return false;
   }
}

static enum vpe_surface_pixel_format
get_surface_format(VkFormat vk_format)
{
   enum vpe_surface_pixel_format result = VPE_SURFACE_PIXEL_FORMAT_INVALID;

   switch (vk_format) {
   case VK_FORMAT_G8_B8R8_2PLANE_420_UNORM:
      result = VPE_SURFACE_PIXEL_FORMAT_VIDEO_420_YCrCb;
      break;
   case VK_FORMAT_R8G8B8A8_UNORM:
      result = VPE_SURFACE_PIXEL_FORMAT_GRPH_ABGR8888;
      break;
   /* Gamescope video recording case */
   case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
      result = VPE_SURFACE_PIXEL_FORMAT_GRPH_ARGB2101010;
      break;
   case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
      result = VPE_SURFACE_PIXEL_FORMAT_GRPH_ABGR2101010;
      break;
   default:
      result = VPE_SURFACE_PIXEL_FORMAT_INVALID;
      RADV_IP_ERROR("Unsupported image format %d\n", vk_format);
      break;
   }
   return result;
}

static enum vpe_color_range
get_cs_range(VkImageProcessColorRangeAMD range)
{
   switch (range) {
   case VK_IMAGE_PROCESS_COLOR_RANGE_FULL_AMD:
      return VPE_COLOR_RANGE_FULL;
   case VK_IMAGE_PROCESS_COLOR_RANGE_STUDIO_AMD:
      return VPE_COLOR_RANGE_STUDIO;
   default:
      return VPE_COLOR_RANGE_FULL;
   }
}

static enum vpe_transfer_function
get_cs_transfer_function(VkImageProcessTransferFunctionAMD transfer_function)
{
   switch (transfer_function) {
   case VK_IMAGE_PROCESS_TF_GAMMA22_AMD:
      return VPE_TF_G22;

   case VK_IMAGE_PROCESS_TF_GAMMA24_AMD:
      return VPE_TF_G24;

   case VK_IMAGE_PROCESS_TF_LINEAR_AMD:
      return VPE_TF_G10;

   case VK_IMAGE_PROCESS_TF_PQ_AMD:
      return VPE_TF_PQ;

   case VK_IMAGE_PROCESS_TF_HLG_AMD:
      return VPE_TF_HLG;

   case VK_IMAGE_PROCESS_TF_SRGB_AMD:
      return VPE_TF_SRGB;

   case VK_IMAGE_PROCESS_TF_BT709_AMD:
      return VPE_TF_BT709;

   case VK_IMAGE_PROCESS_TF_PQ_NORM_AMD:
      return VPE_TF_PQ_NORMALIZED;

   default:
      return VPE_TF_G24;
   }
}

static enum vpe_chroma_cositing
get_cs_cositing(VkImageProcessChromaCositingAMD chroma_cositing)
{
   switch (chroma_cositing) {
   case VK_IMAGE_PROCESS_CHROMA_COSITING_NONE_AMD:
      return VPE_CHROMA_COSITING_NONE;

   case VK_IMAGE_PROCESS_CHROMA_COSITING_LEFT_AMD:
      return VPE_CHROMA_COSITING_LEFT;

   case VK_IMAGE_PROCESS_CHROMA_COSITING_TOPLEFT_AMD:
      return VPE_CHROMA_COSITING_TOPLEFT;

   default:
      return VPE_CHROMA_COSITING_NONE;
   }
}

static enum vpe_color_primaries
get_cs_primaries(VkImageProcessColorPrimariesAMD primaries)
{
   switch (primaries) {
   case VK_IMAGE_PROCESS_COLOR_PRIMARIES_UNSPECIFIED_AMD:
      return VPE_PRIMARIES_BT709;

   case VK_IMAGE_PROCESS_COLOR_PRIMARIES_BT601_AMD:
      return VPE_PRIMARIES_BT601;

   case VK_IMAGE_PROCESS_COLOR_PRIMARIES_BT2020_AMD:
      return VPE_PRIMARIES_BT2020;

   case VK_IMAGE_PROCESS_COLOR_PRIMARIES_JFIF_AMD:
   case VK_IMAGE_PROCESS_COLOR_PRIMARIES_BT709_AMD:
   default:
      return VPE_PRIMARIES_BT709;
   }
}

static void
set_surface_info(struct radv_image_process_handle* ip_handle,
                 struct vpe_surface_info* surface_info,
                 const VkImageProcessResourceInfoAMD* pPictureResource)
{
   struct radv_image_view* image_view = radv_image_view_from_handle(pPictureResource->imageViewBinding);
   struct radv_image* image = image_view->image;
   int array_idx = pPictureResource->baseArrayLayer + image_view->vk.base_array_layer;
   const VkImageProcessColorSpaceInfoAMD* color_space_info = &pPictureResource->colorSpaceInfo;

   surface_info->swizzle = image->planes[0].surface.u.gfx9.swizzle_mode;
   surface_info->format = get_surface_format(image->vk.format);

   /* Color Space info */
   surface_info->cs.encoding = is_yuv_format(surface_info->format)? VPE_PIXEL_ENCODING_YCbCr : VPE_PIXEL_ENCODING_RGB;
   surface_info->cs.range = get_cs_range(color_space_info->range);
   surface_info->cs.tf = get_cs_transfer_function(color_space_info->transferFunction);
   surface_info->cs.cositing = get_cs_cositing(color_space_info->chromaCositing);
   surface_info->cs.primaries = get_cs_primaries(color_space_info->primaries);

   /* DCC info */
   surface_info->dcc.enable = false;
   if (radv_image_has_dcc(image)) {
      /* plane 1: display DCC when DCC_RETILE, otherwise the only DCC plane */
      const struct radeon_surf *surf = &image->planes[0].surface;
      const uint64_t color_off = surf->u.gfx9.surf_offset;
      const bool display_dcc = radv_image_has_display_dcc(image);
      const uint64_t dcc_off = display_dcc ? surf->display_dcc_offset : surf->meta_offset;
      const uint32_t dcc_pitch = display_dcc
         ? (uint32_t)surf->u.gfx9.color.display_dcc_pitch_max + 1
         : (uint32_t)surf->u.gfx9.color.dcc_pitch_max + 1;

      surface_info->dcc.internal_dcc.meta_offset = dcc_off - color_off;
      surface_info->dcc.internal_dcc.meta_pitch = dcc_pitch;
      surface_info->dcc.internal_dcc.dcc_indp_blk = ((surf->u.gfx9.color.dcc.independent_128B_blocks & 0x1) << 1) |
                                                    (surf->u.gfx9.color.dcc.independent_64B_blocks & 0x1);
      surface_info->dcc.enable = true;

      RADV_IP_DEBUG("Format(%d) enable DCC(%s), meta_offset: %lu, meta_pitch: %u, dcc_indp_blk: %u\n",
                     surface_info->format,
                     surface_info->dcc.enable ? "true" : "false",
                     surface_info->dcc.internal_dcc.meta_offset,
                     surface_info->dcc.internal_dcc.meta_pitch,
                     surface_info->dcc.internal_dcc.dcc_indp_blk);
   }

   /* Plane address and size info */
   struct vpe_plane_address* plane_address = &surface_info->address;
   struct vpe_plane_size* plane_size = &surface_info->plane_size;

   plane_address->type = is_yuv_format(surface_info->format)? VPE_PLN_ADDR_TYPE_VIDEO_PROGRESSIVE : VPE_PLN_ADDR_TYPE_GRAPHICS;
   plane_address->tmz_surface = !!(image->vk.create_flags & VK_IMAGE_CREATE_2_PROTECTED_BIT_KHR);

   for (unsigned idx = 0; idx < image->plane_count; idx++) {
      struct radv_image_plane *plane = &image->planes[idx];

      uint64_t offset = plane->surface.u.gfx9.surf_offset + array_idx * plane->surface.u.gfx9.surf_slice_size;
      uint64_t real_addr = image->bindings[0].addr + offset;

      plane_size->surface_size.x         = 0;
      plane_size->surface_size.y         = 0;

      // YUV First Plane
      if (is_yuv_format(surface_info->format)) {
         if (idx == 0) {
            plane_address->video_progressive.luma_addr.quad_part = real_addr;
            plane_size->surface_size.width     = vk_format_get_plane_width(image->vk.format, 0, image->vk.extent.width);
            plane_size->surface_size.height    = vk_format_get_plane_height(image->vk.format, 0, image->vk.extent.height);
            plane_size->surface_pitch          = plane->surface.u.gfx9.surf_pitch * plane->surface.blk_w;
            plane_size->surface_aligned_height = plane_size->surface_size.height;
         } else {
            plane_address->video_progressive.chroma_addr.quad_part = real_addr;
            plane_size->chroma_size.x         = 0;
            plane_size->chroma_size.y         = 0;
            plane_size->chroma_size.width     = vk_format_get_plane_width(image->vk.format, 1, image->vk.extent.width);
            plane_size->chroma_size.height    = vk_format_get_plane_height(image->vk.format, 1, image->vk.extent.height);
            plane_size->chroma_pitch          = plane->surface.u.gfx9.surf_pitch * plane->surface.blk_w;
            plane_size->chrome_aligned_height = plane_size->chroma_size.height;
         }
      } else {
         plane_address->grph.addr.quad_part = real_addr;
         plane_size->surface_size.width     = vk_format_get_plane_width(image->vk.format, 0, image->vk.extent.width);
         plane_size->surface_size.height    = vk_format_get_plane_height(image->vk.format, 0, image->vk.extent.height);
         plane_size->surface_pitch          = plane->surface.u.gfx9.surf_pitch * plane->surface.blk_w;
         plane_size->surface_aligned_height = plane_size->surface_size.height;
      }
   }
}

static void
log_source_dcc(struct radv_image_process_handle *ip_handle, unsigned stream_idx,
               const struct vpe_surface_info *surface_info, const VkImageProcessResourceInfoAMD *resource)
{
   const struct radv_image_view *view = radv_image_view_from_handle(resource->imageViewBinding);
   const struct radv_image *image = view->image;
   const struct radeon_surf *surf = &image->planes[0].surface;
   const struct radeon_winsys_bo *bo = image->bindings[0].bo;

   if (!(ip_handle->log_bits & RADV_IP_LOG_DEBUG) || !radv_image_has_dcc(image))
      return;

   const uint64_t source_va = is_yuv_format(surface_info->format)
                                 ? surface_info->address.video_progressive.luma_addr.quad_part
                                 : surface_info->address.grph.addr.quad_part;

   RADV_IP_DEBUG("Source[%u] DCC: vk_format=%u vpe_format=%u extent=%ux%ux%u samples=%u tiling=%u modifier=0x%llx\n",
                 stream_idx, (unsigned)image->vk.format, (unsigned)surface_info->format,
                 image->vk.extent.width, image->vk.extent.height, image->vk.extent.depth,
                 (unsigned)image->vk.samples, (unsigned)image->vk.tiling, (unsigned long long)surf->modifier);
   RADV_IP_DEBUG("Source[%u] view: format=%u swizzle=%u,%u,%u,%u base_mip=%u mip_levels=%u"
                 " base_layer=%u resource_layer=%u array_layers=%u\n",
                 stream_idx, (unsigned)view->vk.format, (unsigned)view->vk.swizzle.r, (unsigned)view->vk.swizzle.g,
                 (unsigned)view->vk.swizzle.b, (unsigned)view->vk.swizzle.a, view->vk.base_mip_level,
                 image->vk.mip_levels, view->vk.base_array_layer, resource->baseArrayLayer, image->vk.array_layers);
   RADV_IP_DEBUG("Source[%u] binding: image_va=0x%llx range=%llu bo_va=0x%llx bo_size=%llu virtual=%u no_cpu_access=%u\n",
                 stream_idx, (unsigned long long)image->bindings[0].addr,
                 (unsigned long long)image->bindings[0].range, (unsigned long long)bo->va,
                 (unsigned long long)bo->size, (unsigned)bo->is_virtual, (unsigned)bo->vram_no_cpu_access);
   RADV_IP_DEBUG("Source[%u] color: offset=%llu size=%llu slice_size=%llu pitch=%u height=%u bpe=%u swizzle=%u tile_swizzle=%u\n",
                 stream_idx, (unsigned long long)surf->u.gfx9.surf_offset, (unsigned long long)surf->surf_size,
                 (unsigned long long)surf->u.gfx9.surf_slice_size, surf->u.gfx9.surf_pitch,
                 surf->u.gfx9.surf_height, (unsigned)surf->bpe, (unsigned)surf->u.gfx9.swizzle_mode,
                 (unsigned)surf->tile_swizzle);
   RADV_IP_DEBUG("Source[%u] render DCC: offset=%llu size=%u slice_size=%u pitch=%u height=%u\n",
                 stream_idx, (unsigned long long)surf->meta_offset, surf->meta_size, surf->meta_slice_size,
                 (unsigned)surf->u.gfx9.color.dcc_pitch_max + 1, (unsigned)surf->u.gfx9.color.dcc_height);
   RADV_IP_DEBUG("Source[%u] display DCC: separate=%u offset=%llu size=%u pitch=%u height=%u\n",
                 stream_idx, (unsigned)radv_image_has_display_dcc(image), (unsigned long long)surf->display_dcc_offset,
                 surf->u.gfx9.color.display_dcc_size, (unsigned)surf->u.gfx9.color.display_dcc_pitch_max + 1,
                 (unsigned)surf->u.gfx9.color.display_dcc_height);
   RADV_IP_DEBUG("Source[%u] DCC flags: independent_64B=%u independent_128B=%u max_compressed_block_size=%u"
                 " pipe_aligned=%u rb_aligned=%u block=%ux%ux%u meta_levels=%u\n",
                 stream_idx, (unsigned)surf->u.gfx9.color.dcc.independent_64B_blocks,
                 (unsigned)surf->u.gfx9.color.dcc.independent_128B_blocks,
                 (unsigned)surf->u.gfx9.color.dcc.max_compressed_block_size,
                 (unsigned)surf->u.gfx9.color.dcc.pipe_aligned, (unsigned)surf->u.gfx9.color.dcc.rb_aligned,
                 (unsigned)surf->u.gfx9.color.dcc_block_width, (unsigned)surf->u.gfx9.color.dcc_block_height,
                 (unsigned)surf->u.gfx9.color.dcc_block_depth, (unsigned)surf->num_meta_levels);
   RADV_IP_DEBUG("Source[%u] VPE: dcc_enable=%u source_va=0x%llx meta_offset=%llu computed_meta_va=0x%llx"
                 " meta_pitch=%u dcc_indp_blk=%u surface_pitch=%u\n",
                 stream_idx, (unsigned)surface_info->dcc.enable, (unsigned long long)source_va,
                 (unsigned long long)surface_info->dcc.internal_dcc.meta_offset,
                 (unsigned long long)(source_va + surface_info->dcc.internal_dcc.meta_offset),
                 surface_info->dcc.internal_dcc.meta_pitch, (unsigned)surface_info->dcc.internal_dcc.dcc_indp_blk,
                 surface_info->plane_size.surface_pitch);
}

static void
set_if_nonzero_u16(uint16_t* dst, uint16_t value)
{
   if (value)
      *dst = value;
}

static void
set_if_nonzero_u32(uint32_t* dst, uint32_t value)
{
   if (value)
      *dst = value;
}

static uint16_t
vk_hdr_color_xy_to_u16(float value)
{
   return value > 0.0f ? (uint16_t)(value * 50000.0f + 0.5f) : 0;
}

static uint32_t
vk_hdr_nits_to_u32(float value)
{
   return value > 0.0f ? (uint32_t)(value + 0.5f) : 0;
}

static uint32_t
vk_hdr_min_luminance_to_u32(float value)
{
   return value > 0.0f ? (uint32_t)(value * 10000.0f + 0.5f) : 0;
}

static void
set_hdr_metadata(struct radv_image_process_handle* ip_handle,
                 struct vpe_hdr_metadata* hdr_metadata,
                 enum vpe_color_primaries primaries,
                 const VkImageProcessResourceInfoAMD* pPictureResource)
{
   enum vpe_color_primaries pri_idx = (primaries < VPE_PRIMARIES_COUNT)?
                                      primaries : VPE_PRIMARIES_BT709;

   hdr_metadata->redX          = Color_Primaries[pri_idx].redX;
   hdr_metadata->redY          = Color_Primaries[pri_idx].redY;
   hdr_metadata->greenX        = Color_Primaries[pri_idx].greenX;
   hdr_metadata->greenY        = Color_Primaries[pri_idx].greenY;
   hdr_metadata->blueX         = Color_Primaries[pri_idx].blueX;
   hdr_metadata->blueY         = Color_Primaries[pri_idx].blueY;
   hdr_metadata->whiteX        = Color_Primaries[pri_idx].whiteX;
   hdr_metadata->whiteY        = Color_Primaries[pri_idx].whiteY;
   hdr_metadata->min_mastering = Color_Primaries[pri_idx].min_mastering;
   hdr_metadata->max_mastering = Color_Primaries[pri_idx].max_mastering;
   hdr_metadata->max_content   = Color_Primaries[pri_idx].max_content;
   hdr_metadata->avg_content   = Color_Primaries[pri_idx].avg_content;

   const VkHdrMetadataEXT* hdr_metadata_ext = vk_find_struct_const(pPictureResource->pNext, HDR_METADATA_EXT);
   if (hdr_metadata_ext) {
      set_if_nonzero_u16(&hdr_metadata->redX, vk_hdr_color_xy_to_u16(hdr_metadata_ext->displayPrimaryRed.x));
      set_if_nonzero_u16(&hdr_metadata->redY, vk_hdr_color_xy_to_u16(hdr_metadata_ext->displayPrimaryRed.y));
      set_if_nonzero_u16(&hdr_metadata->greenX, vk_hdr_color_xy_to_u16(hdr_metadata_ext->displayPrimaryGreen.x));
      set_if_nonzero_u16(&hdr_metadata->greenY, vk_hdr_color_xy_to_u16(hdr_metadata_ext->displayPrimaryGreen.y));
      set_if_nonzero_u16(&hdr_metadata->blueX, vk_hdr_color_xy_to_u16(hdr_metadata_ext->displayPrimaryBlue.x));
      set_if_nonzero_u16(&hdr_metadata->blueY, vk_hdr_color_xy_to_u16(hdr_metadata_ext->displayPrimaryBlue.y));
      set_if_nonzero_u16(&hdr_metadata->whiteX, vk_hdr_color_xy_to_u16(hdr_metadata_ext->whitePoint.x));
      set_if_nonzero_u16(&hdr_metadata->whiteY, vk_hdr_color_xy_to_u16(hdr_metadata_ext->whitePoint.y));
      set_if_nonzero_u32(&hdr_metadata->min_mastering, vk_hdr_min_luminance_to_u32(hdr_metadata_ext->minLuminance));
      set_if_nonzero_u32(&hdr_metadata->max_mastering, vk_hdr_nits_to_u32(hdr_metadata_ext->maxLuminance));
      set_if_nonzero_u32(&hdr_metadata->max_content, vk_hdr_nits_to_u32(hdr_metadata_ext->maxContentLightLevel));
      set_if_nonzero_u32(&hdr_metadata->avg_content, vk_hdr_nits_to_u32(hdr_metadata_ext->maxFrameAverageLightLevel));
   }
}

static void
set_target_rect(struct radv_image_process_handle* ip_handle,
                struct vpe_rect* target_rect,
                VkOffset2D codedOffset,
                VkExtent2D codedExtent)
{
      target_rect->x      = codedOffset.x;
      target_rect->y      = codedOffset.y;
      target_rect->width  = codedExtent.width;
      target_rect->height = codedExtent.height;
}

static void
set_background_color(struct radv_image_process_handle* ip_handle,
                     struct vpe_color* bg_color,
                     const uint32_t bg_color_in)
{
   bg_color->is_ycbcr = false;
   bg_color->rgba.a = (float)((bg_color_in & 0xFF000000) >> 24) / 255.0;
   bg_color->rgba.r = (float)((bg_color_in & 0x00FF0000) >> 16) / 255.0;
   bg_color->rgba.g = (float)((bg_color_in & 0x0000FF00) >>  8) / 255.0;
   bg_color->rgba.b = (float)((bg_color_in & 0x000000FF) >>  0) / 255.0;
}

static void
set_scaling_info(struct radv_image_process_handle* ip_handle,
                 struct vpe_scaling_info* scaling,
                 const VkImageProcessResourceInfoAMD* pPictureResource,
                 bool use_external_scaling_coeffs,
                 struct vpe_scaling_filter_coeffs* scaling_coeffs)
{
   scaling->src_rect.x      = pPictureResource->srcRect.offset.x;
   scaling->src_rect.y      = pPictureResource->srcRect.offset.y;
   scaling->src_rect.width  = pPictureResource->srcRect.extent.width;
   scaling->src_rect.height = pPictureResource->srcRect.extent.height;
   scaling->dst_rect.x      = pPictureResource->displayRect.offset.x;
   scaling->dst_rect.y      = pPictureResource->displayRect.offset.y;
   scaling->dst_rect.width  = pPictureResource->displayRect.extent.width;
   scaling->dst_rect.height = pPictureResource->displayRect.extent.height;
   scaling->taps.h_taps     = 0;
   scaling->taps.v_taps     = 0;
   scaling->taps.h_taps_c   = 4;
   scaling->taps.v_taps_c   = 4;

   vpe_get_optimal_num_of_taps(ip_handle->vpe_handle, scaling);

   if (use_external_scaling_coeffs) {
      #define HW_NUM_TAPS_CHROMA 4
      #define HW_NUM_PHASES      64

      uint32_t hw_num_taps[2] = { 4, 4 };
      float scaling_ratios[2] = { 1.0, 1.0 };
      const uint32_t h_taps = scaling->taps.h_taps;
      const uint32_t v_taps = scaling->taps.v_taps;

      if (h_taps > 0)
         hw_num_taps[0] = h_taps;
      if (v_taps > 0)
         hw_num_taps[1] = v_taps;

      if (scaling->dst_rect.width > 1)
         scaling_ratios[0] = (float)scaling->src_rect.width / (float)scaling->dst_rect.width;
      if (scaling->dst_rect.height > 1)
         scaling_ratios[1] = (float)scaling->src_rect.height / (float)scaling->dst_rect.height;

      scaling_coeffs->taps.h_taps   = hw_num_taps[0];
      scaling_coeffs->taps.v_taps   = hw_num_taps[1];
      scaling_coeffs->taps.h_taps_c = HW_NUM_TAPS_CHROMA;
      scaling_coeffs->taps.v_taps_c = HW_NUM_TAPS_CHROMA;
      scaling_coeffs->nb_phases     = HW_NUM_PHASES;

      if (scaling_ratios[0] > 0)
         generate_lanczos_coeff(scaling_ratios[0], hw_num_taps[0], HW_NUM_PHASES, scaling_coeffs->horiz_polyphase_coeffs);
      if (scaling_ratios[1] > 0)
         generate_lanczos_coeff(scaling_ratios[1], hw_num_taps[1], HW_NUM_PHASES, scaling_coeffs->vert_polyphase_coeffs);
   }

   /* Disable sharpness */
   scaling->enable_easf                         = false;
   scaling->prefer_easf                         = false;
   scaling->adaptive_sharpeness.enable          = false;
   scaling->adaptive_sharpeness.sharpness_level = 0;
}

static void
set_color_adj(struct radv_image_process_handle* ip_handle,
              struct vpe_color_adjust* color_adj,
              const VkImageProcessResourceInfoAMD* pPictureResource)
{
   const VkImageProcessColorAdjustmentInfoAMD* color_adjustment_info = vk_find_struct_const(pPictureResource->pNext, IMAGE_PROCESS_COLOR_ADJUSTMENT_INFO_AMD);

   color_adj->brightness = 0.0;
   color_adj->contrast   = 1.0;
   color_adj->hue        = 0.0;
   color_adj->saturation = 1.0;

   if (color_adjustment_info) {
      if (color_adjustment_info->brightness)
         color_adj->brightness = color_adjustment_info->brightness;

      if (color_adjustment_info->contrast)
         color_adj->contrast = color_adjustment_info->contrast;

      if (color_adjustment_info->saturation)
         color_adj->saturation = color_adjustment_info->saturation;

      if (color_adjustment_info->hue)
         color_adj->hue = color_adjustment_info->hue;
   }
}

static void
set_blend_info(struct radv_image_process_handle* ip_handle,
               struct vpe_blend_info* blend,
               const VkImageProcessResourceInfoAMD* pPictureResource)
{
   const VkImageProcessBlendInfoAMD* blend_info = vk_find_struct_const(pPictureResource->pNext, IMAGE_PROCESS_BLEND_INFO_AMD);

   blend->blending             = false;
   blend->pre_multiplied_alpha = false;
   blend->global_alpha         = false;
   blend->global_alpha_value   = 0;

   if (blend_info) {
      blend->blending = (blend_info->blending != VK_FALSE);
      blend->pre_multiplied_alpha = (blend_info->preMultipliedAlpha != VK_FALSE);
      blend->global_alpha = (blend_info->globalAlpha != VK_FALSE);
      blend->global_alpha_value = blend_info->globalAlphaValue;
   }
}

/* Rotation and mirror functions are currently disabled */
#if 0
static void
set_rotation(struct radv_image_process_handle* ip_handle,
             struct vpe_rotation* rotation,
             const VkImageProcessResourceInfoAMD* pPictureResource)
{
   *rotation = VPE_ROTATION_ANGLE_0;
}

static void
set_mirror(struct radv_image_process_handle* ip_handle,
           bool* horizontal_mirror,
           bool* vertical_mirror,
           const VkImageProcessResourceInfoAMD* pPictureResource)
{
   *horizontal_mirror = false;
   *vertical_mirror = false;
}
#endif

static void
set_in_stream(struct radv_image_process_handle* ip_handle,
              struct vpe_stream* stream,
              const VkImageProcessResourceInfoAMD* pPictureResource,
              unsigned stream_idx)
{
   set_surface_info(ip_handle, &stream->surface_info, pPictureResource);

   /* Only for debug: DCC frame hangs */
   log_source_dcc(ip_handle, stream_idx, &stream->surface_info, pPictureResource);

   set_hdr_metadata(ip_handle, &stream->hdr_metadata, stream->surface_info.cs.primaries, pPictureResource);
   stream->flags.hdr_metadata = true;

   set_scaling_info(ip_handle, &stream->scaling_info, pPictureResource, true, &stream->polyphase_scaling_coeffs);
   stream->use_external_scaling_coeffs = true;

   set_color_adj(ip_handle, &stream->color_adj, pPictureResource);
   set_blend_info(ip_handle, &stream->blend_info, pPictureResource);

   /* Not implemented */
   stream->rotation          = VPE_ROTATION_ANGLE_0;
   stream->horizontal_mirror = false;
   stream->vertical_mirror   = false;
   stream->enable_luma_key   = false;
   stream->lower_luma_bound  = 0.0;
   stream->upper_luma_bound  = 0.0;
}

static bool
is_tonemapping_required(struct radv_image_process_handle* ip_handle,
                        struct vpe_build_param* build_param,
                        unsigned stream_idx)
{
   bool in_lum_greater_than_out_lum =
      build_param->streams[stream_idx].hdr_metadata.max_mastering > build_param->hdr_metadata.max_mastering;
   enum vpe_transfer_function tf = build_param->streams[stream_idx].surface_info.cs.tf;

   return ((tf == VPE_TF_HLG) ||
           ((tf == VPE_TF_G10 || tf == VPE_TF_PQ) && in_lum_greater_than_out_lum));
}

static void
calculate_tone_mapping_table(struct radv_cmd_buffer* cmd_buffer,
                             struct radv_image_process_handle* ip_handle,
                             struct vpe_build_param* build_param,
                             unsigned stream_idx)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   struct tmlut_data* tm_lutdata = &ip_handle->tm_lutdata[stream_idx];
   bool is_fl_supported = (ip_handle->vpe_ip_version >= VPE_2_0);

   tm_lutdata->lut_ready = false;

   if (is_tonemapping_required(ip_handle, build_param, stream_idx)) {
      RADV_IP_DEBUG("TM is needed for Source Picture Resource[%d]\n", stream_idx);

      if (tm_lutdata->lut_data) {
         if ((tm_lutdata->in_pri  == build_param->streams[stream_idx].surface_info.cs.primaries) &&
             (tm_lutdata->out_pri == build_param->dst_surface.cs.primaries) &&
             (tm_lutdata->in_tf   == build_param->streams[stream_idx].surface_info.cs.tf) &&
             (tm_lutdata->out_tf  == build_param->dst_surface.cs.tf)) {
            RADV_IP_DEBUG("Reuse tone mapping table for Source Picture Resource[%d]\n", stream_idx);
            tm_lutdata->lut_ready = true;
            return;
         }
      } else
         tm_lutdata->lut_data = (uint16_t *)vk_zalloc(&device->vk.alloc, IP_LUT_CPU_SIZE, 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);

      if (tm_lutdata->lut_data) {
         struct tonemap_param tm_par;

         tm_par.tm_handle = ip_handle->tm_handle;
         tm_par.lutDim = IP_LUT_DIM;

         /* Input HDR metadata */
         tm_par.streamMetaData.redPrimaryX               = build_param->streams[stream_idx].hdr_metadata.redX;
         tm_par.streamMetaData.redPrimaryY               = build_param->streams[stream_idx].hdr_metadata.redY;
         tm_par.streamMetaData.greenPrimaryX             = build_param->streams[stream_idx].hdr_metadata.greenX;
         tm_par.streamMetaData.greenPrimaryY             = build_param->streams[stream_idx].hdr_metadata.greenY;
         tm_par.streamMetaData.bluePrimaryX              = build_param->streams[stream_idx].hdr_metadata.blueX;
         tm_par.streamMetaData.bluePrimaryY              = build_param->streams[stream_idx].hdr_metadata.blueY;
         tm_par.streamMetaData.whitePointX               = build_param->streams[stream_idx].hdr_metadata.whiteX;
         tm_par.streamMetaData.whitePointY               = build_param->streams[stream_idx].hdr_metadata.whiteY;
         tm_par.streamMetaData.maxMasteringLuminance     = build_param->streams[stream_idx].hdr_metadata.max_mastering;
         tm_par.streamMetaData.minMasteringLuminance     = build_param->streams[stream_idx].hdr_metadata.min_mastering;
         tm_par.streamMetaData.maxContentLightLevel      = build_param->streams[stream_idx].hdr_metadata.max_content;
         tm_par.streamMetaData.maxFrameAverageLightLevel = build_param->streams[stream_idx].hdr_metadata.avg_content;
         tm_par.inputContainerGamma                      = map_gm_transfer_function(build_param->streams[stream_idx].surface_info.cs.tf);

         /* Output HDR metadata */
         tm_par.dstMetaData.redPrimaryX                  = build_param->hdr_metadata.redX;
         tm_par.dstMetaData.redPrimaryY                  = build_param->hdr_metadata.redY;
         tm_par.dstMetaData.greenPrimaryX                = build_param->hdr_metadata.greenX;
         tm_par.dstMetaData.greenPrimaryY                = build_param->hdr_metadata.greenY;
         tm_par.dstMetaData.bluePrimaryX                 = build_param->hdr_metadata.blueX;
         tm_par.dstMetaData.bluePrimaryY                 = build_param->hdr_metadata.blueY;
         tm_par.dstMetaData.whitePointX                  = build_param->hdr_metadata.whiteX;
         tm_par.dstMetaData.whitePointY                  = build_param->hdr_metadata.whiteY;
         tm_par.dstMetaData.maxMasteringLuminance        = build_param->hdr_metadata.max_mastering;
         tm_par.dstMetaData.minMasteringLuminance        = build_param->hdr_metadata.min_mastering;
         tm_par.dstMetaData.maxContentLightLevel         = build_param->hdr_metadata.max_content;
         tm_par.dstMetaData.maxFrameAverageLightLevel    = build_param->hdr_metadata.avg_content;
         tm_par.outputContainerGamma                     = map_gm_transfer_function(build_param->dst_surface.cs.tf);
         tm_par.outputContainerPrimaries                 = map_gm_primary(build_param->dst_surface.cs.primaries);

         if (tm_generate3DLut(&tm_par, tm_lutdata->lut_data)) {
            RADV_IP_DEBUG("Failed to generate 3DLut table for Source Stream[%d]\n", stream_idx);
            return;
         } else {
            tm_lutdata->in_pri  = build_param->streams[stream_idx].surface_info.cs.primaries;
            tm_lutdata->out_pri = build_param->dst_surface.cs.primaries;
            tm_lutdata->in_tf   = build_param->streams[stream_idx].surface_info.cs.tf;
            tm_lutdata->out_tf  = build_param->dst_surface.cs.tf;
            tm_lutdata->lut_ready = true;
         }

         if (is_fl_supported) {
            uint64_t fl_va;
            void* fl_ptr = NULL;
            unsigned int fl_aligned_size = ALIGN_POT(IP_FASTLOAD_SIZE, 256);

            if (!radv_ip_buffer_upload_alloc(cmd_buffer, fl_aligned_size, &fl_va, &fl_ptr)) {
               vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
               RADV_IP_DEBUG("Failed to alloc 3DLut FL memory for Source Stream[%d]\n", stream_idx);
               return;
            }

            if (tm_generate_formatted_3DLut(tm_lutdata->lut_data,
                                            IP_LUT_DIM,
                                            IP_LUTLF_DIM,
                                            4095.0f,
                                            65535,
                                            fl_ptr)) {
               RADV_IP_DEBUG("Failed to generate formatted 3DLut for Source Stream[%d]\n", stream_idx);
               return;
            }
            tm_lutdata->lut_fl_ready = true;
            tm_lutdata->lut_gpu_va = fl_va;
         }
      }
   }
}

static void
set_tonemap_params(struct radv_image_process_handle* ip_handle,
                   struct vpe_build_param* build_param,
                   unsigned int stream_idx)
{
   struct tmlut_data* tm_lutdata = &ip_handle->tm_lutdata[stream_idx];
   struct vpe_tonemap_params* tm_params = &build_param->streams[stream_idx].tm_params;
   struct vpe_dma_info* dma_info  = &build_param->streams[stream_idx].dma_info;

   tm_params->enable_3dlut = false;
   tm_params->UID          = 0;

   if (tm_lutdata->lut_ready) {
      tm_params->enable_3dlut         = true;
      tm_params->UID                  = stream_idx;
      tm_params->lut_type             = VPE_LUT_TYPE_CPU;
      tm_params->lut_data             = tm_lutdata->lut_data;
      tm_params->lut_dim              = IP_LUT_DIM;
      tm_params->input_pq_norm_factor = 0;
      tm_params->shaper_tf            = tm_lutdata->in_tf;
      tm_params->lut_in_gamut         = tm_lutdata->in_pri;
      tm_params->lut_out_tf           = tm_lutdata->out_tf;
      tm_params->lut_out_gamut        = tm_lutdata->out_pri;

      if (tm_params->shaper_tf == VPE_TF_PQ) {
         uint32_t pq_norm = build_param->streams[stream_idx].hdr_metadata.max_mastering;
         tm_params->shaper_tf = VPE_TF_PQ_NORMALIZED;
         tm_params->input_pq_norm_factor = (uint16_t)CLAMP(pq_norm, 4000, 10000);
      }

      if (tm_lutdata->lut_fl_ready) {
         tm_params->lut_type          = VPE_LUT_TYPE_GPU_3D_SWIZZLE;
         tm_params->lut_container_dim = IP_LUTLF_DIM;
         dma_info->lut3d.data         = tm_lutdata->lut_gpu_va;
         dma_info->lut3d.format       = VPE_SURFACE_PIXEL_FORMAT_GRPH_ABGR16161616;
         dma_info->lut3d.mem_align    = VPE_3DLUT_ALIGNMENT_256;
         dma_info->lut3d.bias         = 0.0f;
         dma_info->lut3d.scale        = 1.0f;
         dma_info->lut3d.tmz          = 0;
      }
   }
}

static bool
set_parameters(struct radv_cmd_buffer* cmd_buffer,
               struct radv_image_process_handle* ip_handle,
               const VkImageProcessInfoAMD* pImageProcessInfo)
{
   struct vpe_build_param* build_param = ip_handle->vpe_build_param;
   const VkImageProcessResourceInfoAMD* pDstPictureResource = &pImageProcessInfo->dstPictureResource;

   RADV_IP_DEBUG("Source Picture Resource Num: %d\n", pImageProcessInfo->srcCount);

   /* Default settings */
   build_param->alpha_mode = VPE_ALPHA_OPAQUE;
   build_param->predication_info.enable = false;

   build_param->enable_frod = false;
   if (ip_handle->vpe_ip_version == VPE_1_1) {
      build_param->num_instances = 2;
      build_param->collaboration_mode = true;
   } else {
      build_param->num_instances = 1;
      build_param->collaboration_mode = false;
   }

   /* Setup output format and color space */
   set_surface_info(ip_handle, &build_param->dst_surface, pDstPictureResource);
   set_hdr_metadata(ip_handle, &build_param->hdr_metadata, build_param->dst_surface.cs.primaries, pDstPictureResource);
   build_param->flags.hdr_metadata = true;
   set_target_rect(ip_handle, &build_param->target_rect, pDstPictureResource->displayRect.offset, pDstPictureResource->displayRect.extent);
   set_background_color(ip_handle, &build_param->bg_color, 0xFF000000);

   /* Set the number of streams based on the source count */
   build_param->num_streams = pImageProcessInfo->srcCount;
   for (unsigned i = 0; i < pImageProcessInfo->srcCount; i++) {
      RADV_IP_DEBUG("Call set_in_stream: for Source Picture Resource[%d]\n", i);
      set_in_stream(ip_handle, &build_param->streams[i], &pImageProcessInfo->pSrcPictureResources[i], i);
      calculate_tone_mapping_table(cmd_buffer, ip_handle, build_param, i);
      set_tonemap_params(ip_handle, build_param, i);
   }

   return true;
}

static void
radv_ip_construct_blt(struct radv_cmd_buffer* cmd_buffer,
                      struct radv_image_process_handle* ip_handle,
                      const VkImageProcessInfoAMD* pImageProcessInfo)
{
   struct radv_device*     device      = radv_cmd_buffer_device(cmd_buffer);
   struct vpe*             vpe_handle  = ip_handle->vpe_handle;
   struct vpe_build_param* build_param = ip_handle->vpe_build_param;
   struct vpe_build_bufs*  build_bufs  = ip_handle->vpe_build_bufs;
   struct vpe_bufs_req     bufs_required;

   void*                   emb_ptr  = NULL;
   unsigned int            emb_size = 0;
   uint64_t                emb_va;

   /* Initialize build parameters for all streams */
   memset(build_param->streams, 0, sizeof(struct vpe_stream) * VPE_MAX_STREAMS);

   /* Set up build parameters for the image processing operation */
   if (!set_parameters(cmd_buffer, ip_handle, pImageProcessInfo)) {
      RADV_IP_ERROR("Failed to set parameters for image processing\n");
      vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_INITIALIZATION_FAILED);
      return;
   }

   if (VPE_STATUS_OK != vpe_check_support(vpe_handle, build_param, &bufs_required)) {
      RADV_IP_ERROR("vpe_check_support return failed\n");
      vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_INITIALIZATION_FAILED);
      return;
   }

   radeon_check_space(device->ws, cmd_buffer->cs->b, bufs_required.cmd_buf_size / 4);

   emb_size = ALIGN_POT(bufs_required.emb_buf_size, 256);
   if (!radv_ip_buffer_upload_alloc(cmd_buffer, emb_size, &emb_va, &emb_ptr)) {
      vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_OUT_OF_DEVICE_MEMORY);
      return;
   }

   build_bufs->cmd_buf.cpu_va = (uintptr_t)(cmd_buffer->cs->b->buf + cmd_buffer->cs->b->cdw);
   build_bufs->cmd_buf.gpu_va = 0;
   build_bufs->cmd_buf.size = cmd_buffer->cs->b->max_dw * 4;
   build_bufs->cmd_buf.tmz = false;

   build_bufs->emb_buf.cpu_va = (uintptr_t)emb_ptr;
   build_bufs->emb_buf.gpu_va = emb_va;
   build_bufs->emb_buf.size = emb_size;
   build_bufs->emb_buf.tmz  = false;

   if (VPE_STATUS_OK != vpe_build_commands(vpe_handle, build_param, build_bufs)) {
      RADV_IP_ERROR("vpe_build_commands return failed\n");
      vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_INITIALIZATION_FAILED);
      return;
   }

   cmd_buffer->cs->b->cdw += (build_bufs->cmd_buf.size / 4);

   for (unsigned i = 0; i < pImageProcessInfo->srcCount; i++) {
      const VkImageProcessResourceInfoAMD* pSrcPictureResource = &pImageProcessInfo->pSrcPictureResources[i];
      struct radv_image_view *src_iv = radv_image_view_from_handle(pSrcPictureResource->imageViewBinding);
      struct radv_image *src_image = src_iv->image;
      radv_cs_add_buffer(device->ws, cmd_buffer->cs->b, src_image->bindings[0].bo);
   }
   const VkImageProcessResourceInfoAMD* pDstPictureResource = &pImageProcessInfo->dstPictureResource;
   struct radv_image_view *dst_iv = radv_image_view_from_handle(pDstPictureResource->imageViewBinding);
   struct radv_image *dst_image = dst_iv->image;
   radv_cs_add_buffer(device->ws, cmd_buffer->cs->b, dst_image->bindings[0].bo);

   RADV_IP_DEBUG("radv_ip_construct_blt end\n");
}

/* Main Image Process Command.
 * Executes an image processing operation on the specified command buffer using the provided image process info.
 */
VKAPI_ATTR void VKAPI_CALL
radv_CmdImageProcessAMD(VkCommandBuffer              commandBuffer,
                        const VkImageProcessInfoAMD* pImageProcessInfo)
{
   VK_FROM_HANDLE(radv_cmd_buffer, cmd_buffer, commandBuffer);
   struct radv_device* device = radv_cmd_buffer_device(cmd_buffer);
   struct radv_image_process_handle* ip_handle = device->imgprocess_handle;
   struct radv_image_view* src_iv;
   struct radv_image_view* dst_iv;
   uint32_t src_rect_width, src_rect_height, dst_rect_width, dst_rect_height;
   float scaling_ratio[2];

   RADV_IP_DEBUG("radv_CmdImageProcessAMD start\n");

   if (!device->imgprocess_handle) {
      RADV_IP_ERROR("No image process handle, you did not enable the Image Process Extension when creating the device\n");
      vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_INITIALIZATION_FAILED);
      return;
   }

   if (!pImageProcessInfo) {
      RADV_IP_INFO("No Image Process Info\n");
      vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_INITIALIZATION_FAILED);
      return;
   }

   /* Maybe we can support multi pass blending in the feature ? */
   if (pImageProcessInfo->srcCount > VPE_MAX_STREAMS) {
      RADV_IP_ERROR("Source picture resource count exceeds maximum supported streams\n");
      vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_INITIALIZATION_FAILED);
      return;
   }

   for (unsigned i = 0; i < pImageProcessInfo->srcCount; ++i) {
      const VkImageProcessResourceInfoAMD* pSrcPictureResource = &pImageProcessInfo->pSrcPictureResources[i];

      /* Get source image view and check if resource is valid */
      src_iv = radv_image_view_from_handle(pImageProcessInfo->pSrcPictureResources[i].imageViewBinding);
      if (!src_iv || !src_iv->image) {
         RADV_IP_ERROR("Cannot get source image [%d] resource\n", i);
         vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_INITIALIZATION_FAILED);
         return;
      }

      /* Get scaling ratio info */
      src_rect_width  = pSrcPictureResource->srcRect.extent.width;
      src_rect_height = pSrcPictureResource->srcRect.extent.height;
      dst_rect_width  = pSrcPictureResource->displayRect.extent.width;
      dst_rect_height = pSrcPictureResource->displayRect.extent.height;
      scaling_ratio[0] = (float)src_rect_width  / dst_rect_width;
      scaling_ratio[1] = (float)src_rect_height / dst_rect_height;

      if ((scaling_ratio[0] > VPE_MAX_GEOMETRIC_DOWNSCALE) || (scaling_ratio[1] > VPE_MAX_GEOMETRIC_DOWNSCALE)) {
         vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_FORMAT_NOT_SUPPORTED);
         return;
      }
   }

   /* Get destination image view and check if resource is valid */
   dst_iv = radv_image_view_from_handle(pImageProcessInfo->dstPictureResource.imageViewBinding);
   if (!dst_iv || !dst_iv->image) {
      RADV_IP_ERROR("Cannot get destination image resource\n");
      vk_command_buffer_set_error(&cmd_buffer->vk, VK_ERROR_INITIALIZATION_FAILED);
      return;
   }

   /* Just for debug */
   radv_vpe_show_process_info(ip_handle, pImageProcessInfo);

   radv_ip_construct_blt(cmd_buffer, ip_handle, pImageProcessInfo);

   RADV_IP_DEBUG("radv_CmdImageProcessAMD end\n");
}

/* Query the image process capabilities of the physical device.
 * Not implemented yet.
 * Should be able to return the capabilities of the image process hardware, ex: blending / rotation / scaling / hdr / color conversion.
 */
VKAPI_ATTR VkResult VKAPI_CALL
radv_GetPhysicalDeviceImageProcessCapabilitiesAMD(VkPhysicalDevice                  physicalDevice,
                                                  const VkImageProcessQueryInfoAMD* pImageProcessInfo,
                                                  VkImageProcessCapabilitiesAMD*    pCapabilities)
{
   return VK_SUCCESS;
}


static bool
radv_set_vpe_init_data(const struct radv_device* device, struct vpe_init_data* params)
{
   struct radv_physical_device *pdev = radv_device_physical(device);

   switch(pdev->info.vpe_ip_version) {
   case VPE_1_0:
   case VPE_1_1:
   case VPE_2_0:
   case VPE_2_2:
      break;
   case VPE_UNKNOWN:
   default:
      return false;
   }

   params->ver_major = pdev->info.ip[AMD_IP_VPE].ver_major;
   params->ver_minor = pdev->info.ip[AMD_IP_VPE].ver_minor;
   params->ver_rev   = pdev->info.ip[AMD_IP_VPE].ver_rev;

   memset(&params->debug, 0, sizeof(struct vpe_debug_options));

#if IF_USE_VK_ALLOC
   params->funcs.mem_ctx = (void*)device;
#endif
   params->funcs.log     = radv_vpe_log;
   params->funcs.zalloc  = radv_vpe_zalloc;
   params->funcs.free    = radv_vpe_free;
   return true;
}

void
radv_destroy_image_process_handle(struct radv_device* device)
{
   if (!device->imgprocess_handle)
      return;

   struct radv_image_process_handle *ip_handle = device->imgprocess_handle;

   RADV_IP_INFO("RADV ImageProcess Destroy\n");

   if (ip_handle->tm_lutdata) {
      for (int i = 0; i < VPE_MAX_STREAMS; i++) {
         if (ip_handle->tm_lutdata[i].lut_data)
            vk_free(&device->vk.alloc, ip_handle->tm_lutdata[i].lut_data);
      }
      vk_free(&device->vk.alloc, ip_handle->tm_lutdata);
   }

   if (ip_handle->tm_handle)
      tm_destroy(&ip_handle->tm_handle);

   if (ip_handle->vpe_build_bufs)
      vk_free(&device->vk.alloc, ip_handle->vpe_build_bufs);

   if (ip_handle->vpe_build_param) {
      if (ip_handle->vpe_build_param->streams)
         vk_free(&device->vk.alloc, ip_handle->vpe_build_param->streams);
      vk_free(&device->vk.alloc, ip_handle->vpe_build_param);
   }

   if (ip_handle->vpe_handle)
      vpe_destroy(&ip_handle->vpe_handle);

   vk_free(&device->vk.alloc, ip_handle);
}

struct radv_image_process_handle*
radv_create_image_process_handle(struct radv_device* device)
{
   struct radv_physical_device *pdev = radv_device_physical(device);

   struct radv_image_process_handle *ip_handle =
      vk_zalloc(&device->vk.alloc, sizeof(*ip_handle), 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);

   if (!ip_handle)
      return NULL;

   ip_handle->log_bits = (uint8_t)debug_get_num_option("RADV_IP_LOG_FLAG", 0);

   ip_handle->vpe_ip_version = pdev->info.vpe_ip_version;
   ip_handle->gfx_level = pdev->info.gfx_level;

   RADV_IP_DEBUG("VPE IP version: %d\n", ip_handle->vpe_ip_version);
   RADV_IP_DEBUG("GFX level: %d\n", ip_handle->gfx_level);

   /* 1. Check VPE version and create vpe handle (connect to vpelib) */
   struct vpe_init_data init_data = {0};
   if (!radv_set_vpe_init_data(device, &init_data)) {
      RADV_IP_ERROR("VPE not available\n");
      vk_free(&device->vk.alloc, ip_handle);
      return NULL;
   }
   ip_handle->vpe_handle = vpe_create(&init_data);
   if (!ip_handle->vpe_handle) {
      RADV_IP_ERROR("Create VPE handle failed\n");
      vk_free(&device->vk.alloc, ip_handle);
      return NULL;
   }

   /* 2. Allocate VPE parameters structure */
   ip_handle->vpe_build_param = vk_zalloc(&device->vk.alloc, sizeof(struct vpe_build_param), 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!ip_handle->vpe_build_param) {
      RADV_IP_ERROR("Allocate VPE build_param failed\n");
      vpe_destroy(&ip_handle->vpe_handle);
      vk_free(&device->vk.alloc, ip_handle);
      return NULL;
   }

   /* 3. Allocate VPE stream structure */
   ip_handle->vpe_build_param->streams = vk_zalloc(&device->vk.alloc, sizeof(struct vpe_stream) * VPE_MAX_STREAMS, 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!ip_handle->vpe_build_param->streams) {
      RADV_IP_ERROR("Allocate VPE stream failed\n");
      vk_free(&device->vk.alloc, ip_handle->vpe_build_param);
      vpe_destroy(&ip_handle->vpe_handle);
      vk_free(&device->vk.alloc, ip_handle);
      return NULL;
   }

   /* 4. Allocate VPE buffers structure */
   ip_handle->vpe_build_bufs = vk_zalloc(&device->vk.alloc, sizeof(struct vpe_build_bufs), 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!ip_handle->vpe_build_bufs) {
      RADV_IP_ERROR("Allocate VPE build_bufs failed\n");
      vk_free(&device->vk.alloc, ip_handle->vpe_build_param->streams);
      vk_free(&device->vk.alloc, ip_handle->vpe_build_param);
      vpe_destroy(&ip_handle->vpe_handle);
      vk_free(&device->vk.alloc, ip_handle);
      return NULL;
   }

   ip_handle->tm_handle = tm_create();
   if (!ip_handle->tm_handle) {
      RADV_IP_ERROR("Create TM handle failed\n");
      vk_free(&device->vk.alloc, ip_handle->vpe_build_bufs);
      vk_free(&device->vk.alloc, ip_handle->vpe_build_param->streams);
      vk_free(&device->vk.alloc, ip_handle->vpe_build_param);
      vpe_destroy(&ip_handle->vpe_handle);
      vk_free(&device->vk.alloc, ip_handle);
      return NULL;
   }

   ip_handle->tm_lutdata = vk_zalloc(&device->vk.alloc, sizeof(struct tmlut_data) * VPE_MAX_STREAMS, 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!ip_handle->tm_lutdata) {
      RADV_IP_ERROR("Allocate TM LUT data failed\n");
      tm_destroy(&ip_handle->tm_handle);
      vk_free(&device->vk.alloc, ip_handle->vpe_build_bufs);
      vk_free(&device->vk.alloc, ip_handle->vpe_build_param->streams);
      vk_free(&device->vk.alloc, ip_handle->vpe_build_param);
      vpe_destroy(&ip_handle->vpe_handle);
      vk_free(&device->vk.alloc, ip_handle);
      return NULL;
   }

   RADV_IP_INFO("RADV ImageProcess handle is created with IP version %d, driver version: 2026_11_17_001\n", ip_handle->vpe_ip_version);

   return ip_handle;
}

void
radv_probe_vpe(struct radv_physical_device* pdev)
{
   pdev->image_process_enabled = false;

   if (pdev->info.vpe_ip_version != VPE_UNKNOWN)
      pdev->image_process_enabled = true;
}
