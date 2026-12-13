/*
 * Copyright 2024 Autodesk, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#include "wsi_common_metal_layer.h"

#include "vk_format.h"

#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>

void
wsi_metal_layer_size(const CAMetalLayer *metal_layer,
   uint32_t *width, uint32_t *height)
{
   @autoreleasepool {
      /* The reason why "drawableSize" is not being used here because it will
       * only return non-zero values if there has actually been any kind of
       * drawable allocated (acquired). Without this we also run into crashes
       * in KosmicKrisp. Initializing the CAMetalLayer with a NSView with
       * a frame does not create the drawable. Due to this, we fail/crash
       * tests in the following Vulkan CTS test family:
       * dEQP-VK.wsi.metal.surface.*
       *
       * There are 2 possible ways to fix this:
       * 1. The one implemented.
       * 2. Return the special value allowed by the spec to state that we will
       *    actually give it a value once the swapchain is created
       *    https://docs.vulkan.org/refpages/latest/refpages/source/VkSurfaceCapabilitiesKHR.html
       */
      CGSize size = metal_layer.bounds.size;
      CGFloat scaleFactor = metal_layer.contentsScale;
      size.width *= scaleFactor;
      size.height *= scaleFactor;

      if (width)
         *width = size.width;
      if (height)
         *height = size.height;
   }
}

static VkResult
get_mtl_pixel_format(VkFormat format, MTLPixelFormat *metal_format)
{
   switch (format) {
      case VK_FORMAT_B8G8R8A8_SRGB:
         *metal_format = MTLPixelFormatBGRA8Unorm_sRGB;
         break;
      case VK_FORMAT_B8G8R8A8_UNORM:
         *metal_format = MTLPixelFormatBGRA8Unorm;
         break;
      case VK_FORMAT_R16G16B16A16_SFLOAT:
         *metal_format = MTLPixelFormatRGBA16Float;
         break;
      case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
         *metal_format = MTLPixelFormatRGB10A2Unorm;
         break;
      case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
         *metal_format = MTLPixelFormatBGR10A2Unorm;
         break;
      default:
         return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   return VK_SUCCESS;
}

static VkResult
get_color_space_info(VkColorSpaceKHR color_space, CGColorSpaceRef *cg_color_space,
                     bool *wants_edr)
{
   CFStringRef color_space_name;
   switch (color_space) {
      case VK_COLOR_SPACE_SRGB_NONLINEAR_KHR:
         color_space_name = kCGColorSpaceSRGB;
         *wants_edr = false;
         break;
      case VK_COLOR_SPACE_DISPLAY_P3_NONLINEAR_EXT:
         color_space_name = kCGColorSpaceDisplayP3;
         *wants_edr = false;
         break;
      case VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT:
         color_space_name = kCGColorSpaceExtendedLinearSRGB;
         *wants_edr = true;
         break;
      case VK_COLOR_SPACE_DISPLAY_P3_LINEAR_EXT:
         color_space_name = kCGColorSpaceLinearDisplayP3;
         *wants_edr = true;
         break;
      case VK_COLOR_SPACE_DCI_P3_NONLINEAR_EXT:
         color_space_name = kCGColorSpaceDCIP3;
         *wants_edr = false;
         break;
      case VK_COLOR_SPACE_BT709_NONLINEAR_EXT:
         color_space_name = kCGColorSpaceITUR_709;
         *wants_edr = false;
         break;
      case VK_COLOR_SPACE_BT2020_LINEAR_EXT:
         color_space_name = kCGColorSpaceLinearITUR_2020;
         *wants_edr = false;
         break;
      case VK_COLOR_SPACE_HDR10_ST2084_EXT:
         color_space_name = kCGColorSpaceITUR_2100_PQ;
         *wants_edr = true;
         break;
      case VK_COLOR_SPACE_HDR10_HLG_EXT:
         color_space_name = kCGColorSpaceITUR_2100_HLG;
         *wants_edr = true;
         break;
      case VK_COLOR_SPACE_ADOBERGB_NONLINEAR_EXT:
         color_space_name = kCGColorSpaceAdobeRGB1998;
         *wants_edr = false;
         break;
      case VK_COLOR_SPACE_PASS_THROUGH_EXT:
         color_space_name = nil;
         *wants_edr = false;
         break;
      case VK_COLOR_SPACE_EXTENDED_SRGB_NONLINEAR_EXT:
         color_space_name = kCGColorSpaceExtendedSRGB;
         *wants_edr = true;
         break;
      default:
         return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }

   if (color_space_name) {
      *cg_color_space = CGColorSpaceCreateWithName(color_space_name);
   } else {
      *cg_color_space = nil;
   }

   return VK_SUCCESS;
}

void
wsi_metal_layer_set_immediate(const CAMetalLayer *metal_layer,
                              bool enable_immediate)
{
   metal_layer.displaySyncEnabled = !enable_immediate;
}

VkResult
wsi_metal_layer_configure(const CAMetalLayer *metal_layer,
   uint32_t width, uint32_t height, uint32_t image_count,
   VkFormat format, VkColorSpaceKHR color_space,
   bool enable_opaque, bool enable_immediate, bool framebuffer_only)
{
   @autoreleasepool {
      MTLPixelFormat metal_format;
      VkResult result = get_mtl_pixel_format(format, &metal_format);
      if (result != VK_SUCCESS)
         return result;

      CGColorSpaceRef cg_color_space;
      bool wants_edr;
      result = get_color_space_info(color_space, &cg_color_space, &wants_edr);
      if (result != VK_SUCCESS)
         return result;

      if (metal_layer.device == nil)
         metal_layer.device = metal_layer.preferredDevice;

      /* So acquire timeout works */
      metal_layer.allowsNextDrawableTimeout = YES;
      metal_layer.framebufferOnly = framebuffer_only;

      metal_layer.maximumDrawableCount = image_count;
      metal_layer.drawableSize = (CGSize){.width = width, .height = height};
      metal_layer.opaque = enable_opaque;
      metal_layer.displaySyncEnabled = !enable_immediate;
      metal_layer.pixelFormat = metal_format;

      metal_layer.colorspace = cg_color_space;
      metal_layer.wantsExtendedDynamicRangeContent = wants_edr && vk_format_is_float(format);
      /* Needs release: https://github.com/KhronosGroup/MoltenVK/issues/940 */
      CGColorSpaceRelease(cg_color_space);
   }

   return VK_SUCCESS;
}

/* Note: HDR data is in big endian */
struct cie1931xy {
   uint16_t x;
   uint16_t y;
} __attribute__((packed));
static_assert(sizeof(struct cie1931xy) == 4, "cie1931xy must be 4 bytes");

struct mastering_display_color_volume {
   struct cie1931xy display_primaries[3];
   struct cie1931xy white_point;
   uint32_t max_display_mastering_luminance;
   uint32_t min_display_mastering_luminance;
} __attribute__((packed));
static_assert(sizeof(struct mastering_display_color_volume) == 24,
              "mastering_display_color_volume must be 24 bytes");

struct content_light_level_info {
   uint16_t max_content_light_level;
   uint16_t max_pic_average_light_level;
} __attribute__((packed));
static_assert(sizeof(struct content_light_level_info) == 4,
              "content_light_level_info must be 4 bytes");

static inline uint16_t
chromaticity_to_cie1931(float value)
{
   /* 1 unit = 0.00002 */
   return __builtin_bswap16((uint16_t)(value * 50000.0f));
}

static inline struct cie1931xy
vk_xy_color_ext_to_cie1931xy(VkXYColorEXT xy)
{
   return (struct cie1931xy){
      .x = chromaticity_to_cie1931(xy.x),
      .y = chromaticity_to_cie1931(xy.y),
   };
}

static inline uint32_t
nits_to_mastering_luminance(float nits)
{
   /* 1 unit = 0.0001 nits */
   return __builtin_bswap32((uint32_t)(nits * 10000.0f));
}

static inline uint16_t
nits_to_light_level(float nits)
{
   return __builtin_bswap16((uint16_t)nits);
}

void
wsi_metal_layer_set_hdr_metadata(const CAMetalLayer *metal_layer,
                                 const VkHdrMetadataEXT *metadata)
{
   /* Convert to HDR10 metadata. Apple does not provide structures for this,
    * so we roll our own based on the spec. */
   struct mastering_display_color_volume color_volume = {
       .display_primaries[0] = vk_xy_color_ext_to_cie1931xy(metadata->displayPrimaryGreen),
       .display_primaries[1] = vk_xy_color_ext_to_cie1931xy(metadata->displayPrimaryBlue),
       .display_primaries[2] = vk_xy_color_ext_to_cie1931xy(metadata->displayPrimaryRed),
       .white_point = vk_xy_color_ext_to_cie1931xy(metadata->whitePoint),
       .max_display_mastering_luminance = nits_to_mastering_luminance(metadata->maxLuminance),
       .min_display_mastering_luminance = nits_to_mastering_luminance(metadata->minLuminance),
   };
   struct content_light_level_info light_level = {
       .max_content_light_level = nits_to_light_level(metadata->maxContentLightLevel),
       .max_pic_average_light_level = nits_to_light_level(metadata->maxFrameAverageLightLevel),
   };

   @autoreleasepool {
      NSData* display_info = [NSData dataWithBytesNoCopy:&color_volume
                                                  length:sizeof(color_volume)
                                            freeWhenDone:false];
      NSData* content_info = [NSData dataWithBytesNoCopy:&light_level
                                                  length:sizeof(light_level)
                                            freeWhenDone:false];
      CAEDRMetadata* edr_metadata = [CAEDRMetadata HDR10MetadataWithDisplayInfo:display_info
                                                                    contentInfo:content_info
                                                             opticalOutputScale:1];
      metal_layer.EDRMetadata = edr_metadata;
   }
}

CAMetalDrawable *
wsi_metal_layer_acquire_drawable(const CAMetalLayer *metal_layer)
{
   @autoreleasepool {
      id<CAMetalDrawable> drawable = [metal_layer nextDrawable];
      return (CAMetalDrawable *)[drawable retain];
   }
}

void
wsi_metal_release_drawable(CAMetalDrawable *drawable_ptr)
{
   [(id<CAMetalDrawable>)drawable_ptr release];
}

void
wsi_metal_layer_add_presented_handler(CAMetalDrawable *drawable_ptr,
                                      void (*presented_handler)(void *, uint64_t),
                                      void *present_info_ptr, uint64_t present_id)
{
   @autoreleasepool {
      id<CAMetalDrawable> drawable = (id<CAMetalDrawable>)drawable_ptr;
      [drawable addPresentedHandler: ^(id<MTLDrawable> mtlDrwbl) {
         presented_handler(present_info_ptr, present_id);
      }];
   }
}

struct wsi_metal_layer_blit_context {
   id<MTLDevice> device;
   id<MTLCommandQueue> commandQueue;
};

struct wsi_metal_layer_blit_context *
wsi_create_metal_layer_blit_context()
{
   @autoreleasepool {
      struct wsi_metal_layer_blit_context *context = malloc(sizeof(struct wsi_metal_layer_blit_context));
      memset((void*)context, 0, sizeof(*context));

      context->device = MTLCreateSystemDefaultDevice();
      context->commandQueue = [context->device newCommandQueue];

      return context;
   }
}

void
wsi_destroy_metal_layer_blit_context(struct wsi_metal_layer_blit_context *context)
{
   [context->commandQueue release];
   [context->device release];
   context->device = nil;
   context->commandQueue = nil;
   free(context);
}

void
wsi_metal_layer_blit_and_present(struct wsi_metal_layer_blit_context *context,
   CAMetalDrawable **drawable_ptr, void *buffer,
   uint32_t width, uint32_t height, uint32_t row_pitch)
{
   @autoreleasepool {
      id<CAMetalDrawable> drawable = [(id<CAMetalDrawable>)*drawable_ptr autorelease];

      id<MTLCommandBuffer> commandBuffer = [context->commandQueue commandBuffer];
      id<MTLBlitCommandEncoder> commandEncoder = [commandBuffer blitCommandEncoder];

      NSUInteger image_size = height * row_pitch;
      id<MTLBuffer> image_buffer = [[context->device newBufferWithBytesNoCopy:buffer
         length:image_size
         options:MTLResourceStorageModeShared
         deallocator:nil] autorelease];

      [commandEncoder copyFromBuffer:image_buffer
         sourceOffset:0
         sourceBytesPerRow:row_pitch
         sourceBytesPerImage:image_size
         sourceSize:MTLSizeMake(width, height, 1)
         toTexture:drawable.texture
         destinationSlice:0
         destinationLevel:0
         destinationOrigin:MTLOriginMake(0, 0, 0)];
      [commandEncoder endEncoding];
      [commandBuffer presentDrawable:drawable];
      [commandBuffer commit];

      *drawable_ptr = nil;
   }
}

void
wsi_metal_layer_present(CAMetalDrawable **drawable_ptr)
{
   @autoreleasepool {
      id<CAMetalDrawable> drawable = [(id<CAMetalDrawable>)*drawable_ptr autorelease];
      [drawable present];

      *drawable_ptr = nil;
   }
}

#if defined(MAC_OS_VERSION_26_0) && __MAC_OS_X_VERSION_MIN_REQUIRED >= MAC_OS_VERSION_26_0
struct wsi_metal_blit_slot {
   id<MTL4CommandAllocator> allocator;
   id<MTL4CommandBuffer> commandBuffer;
   id<MTL4ArgumentTable> argTable;
};

struct wsi_metal_layer_texture_blit_context {
   uint64_t device_id;
   MTLPixelFormat format;
   bool opaque;
   CAMetalLayer *layer;
   id<MTL4CommandQueue> commandQueue;
   id<MTLResidencySet> residencySet;
   id<MTLRenderPipelineState> pipeline;
   id<MTLEvent> event;
   uint32_t slot_count;
   struct wsi_metal_blit_slot slots[];
};

static id<MTLRenderPipelineState>
wsi_metal_create_blit_pipeline(id<MTLDevice> device, MTLPixelFormat metal_format,
                               bool opaque)
{
   static const char *blit_shader_src =
      "#include <metal_stdlib>\n"
      "using namespace metal;\n"
      "vertex float4 wsi_blit_vs(uint vid [[vertex_id]]) {\n"
      "   return float4(vid == 1 ? 3.0 : -1.0, vid == 2 ? 3.0 : -1.0, 0.0, 1.0);\n"
      "}\n"
      "fragment float4 wsi_blit_fs(float4 pos [[position]],\n"
      "                            texture2d<float> tex [[texture(0)]]) {\n"
      "   uint2 p = uint2(pos.xy);\n"
      "   if (p.x >= tex.get_width() || p.y >= tex.get_height())\n"
      "      return float4(0.0, 0.0, 0.0, 0.0);\n"
      "   return tex.read(p);\n"
      "}\n"
      "fragment float4 wsi_blit_fs_opaque(float4 pos [[position]],\n"
      "                                   texture2d<float> tex [[texture(0)]]) {\n"
      "   uint2 p = uint2(pos.xy);\n"
      "   if (p.x >= tex.get_width() || p.y >= tex.get_height())\n"
      "      return float4(0.0, 0.0, 0.0, 1.0);\n"
      "   float4 c = tex.read(p);\n"
      "   c.a = 1.0;\n"
      "   return c;\n"
      "}\n";

   NSError *error = nil;
   NSString *source = [NSString stringWithUTF8String:blit_shader_src];
   id<MTLLibrary> library =
      [[device newLibraryWithSource:source options:nil error:&error] autorelease];
   if (!library)
      return nil;

   id<MTLFunction> vs = [[library newFunctionWithName:@"wsi_blit_vs"] autorelease];
   id<MTLFunction> fs = [[library newFunctionWithName:
      opaque ? @"wsi_blit_fs_opaque" : @"wsi_blit_fs"] autorelease];
   if (!vs || !fs)
      return nil;

   MTLRenderPipelineDescriptor *desc = [[MTLRenderPipelineDescriptor new] autorelease];
   desc.vertexFunction = vs;
   desc.fragmentFunction = fs;
   desc.colorAttachments[0].pixelFormat = metal_format;

   return [device newRenderPipelineStateWithDescriptor:desc error:&error];
}

struct wsi_metal_layer_texture_blit_context *
wsi_create_metal_layer_texture_blit_context(const CAMetalLayer *metal_layer,
   VkFormat format, uint32_t image_count, bool opaque,
   const struct wsi_metal_layer_texture_blit_context *old_context)
{
   @autoreleasepool {
      MTLPixelFormat metal_format;
      if (get_mtl_pixel_format(format, &metal_format) != VK_SUCCESS)
         return NULL;

      id<MTLDevice> device = metal_layer.device;
      if (!device || image_count == 0)
         return NULL;

      uint64_t device_id = device.registryID;
      id<MTLRenderPipelineState> pipeline = nil;
      if (old_context && old_context->device_id == device_id &&
          old_context->format == metal_format && old_context->opaque == opaque)
         pipeline = [old_context->pipeline retain];
      else
         pipeline = wsi_metal_create_blit_pipeline(device, metal_format, opaque);
      if (!pipeline)
         return NULL;

      id<MTL4CommandQueue> queue = [device newMTL4CommandQueue];
      id<MTLEvent> event = [device newEvent];
      MTLResidencySetDescriptor *res_desc = [[MTLResidencySetDescriptor new] autorelease];
      res_desc.initialCapacity = image_count;
      NSError *error = nil;
      id<MTLResidencySet> res_set =
         [device newResidencySetWithDescriptor:res_desc error:&error];
      if (!queue || !event || !res_set) {
         [res_set release];
         [event release];
         [queue release];
         [pipeline release];
         return NULL;
      }

      size_t size = sizeof(struct wsi_metal_layer_texture_blit_context) +
                    image_count * sizeof(struct wsi_metal_blit_slot);
      struct wsi_metal_layer_texture_blit_context *context = calloc(1, size);
      if (!context) {
         [res_set release];
         [event release];
         [queue release];
         [pipeline release];
         return NULL;
      }

      context->device_id = device_id;
      context->format = metal_format;
      context->opaque = opaque;
      context->layer = [(CAMetalLayer *)metal_layer retain];
      context->commandQueue = queue;
      context->residencySet = res_set;
      context->pipeline = pipeline;
      context->event = event;
      context->slot_count = image_count;

      MTL4ArgumentTableDescriptor *arg_desc =
         [[MTL4ArgumentTableDescriptor new] autorelease];
      arg_desc.maxTextureBindCount = 1;

      for (uint32_t i = 0; i < image_count; i++) {
         context->slots[i].allocator = [device newCommandAllocator];
         context->slots[i].commandBuffer = [device newCommandBuffer];
         context->slots[i].argTable =
            [device newArgumentTableWithDescriptor:arg_desc error:&error];
         if (!context->slots[i].allocator ||
             !context->slots[i].commandBuffer ||
             !context->slots[i].argTable) {
            wsi_destroy_metal_layer_texture_blit_context(context);
            return NULL;
         }
      }

      [queue addResidencySet:res_set];
      [queue addResidencySet:metal_layer.residencySet];
      return context;
   }
}

void
wsi_destroy_metal_layer_texture_blit_context(
   struct wsi_metal_layer_texture_blit_context *context)
{
   if (!context)
      return;
   @autoreleasepool {
      [context->commandQueue removeResidencySet:context->layer.residencySet];
      [context->commandQueue removeResidencySet:context->residencySet];
      for (uint32_t i = 0; i < context->slot_count; i++) {
         [context->slots[i].argTable release];
         [context->slots[i].commandBuffer release];
         [context->slots[i].allocator release];
      }
      [context->residencySet release];
      [context->event release];
      [context->pipeline release];
      [context->commandQueue release];
      [context->layer release];
   }
   free(context);
}

void
wsi_metal_layer_texture_blit_add_texture(
   struct wsi_metal_layer_texture_blit_context *context, void *src_texture)
{
   @autoreleasepool {
      id<MTLTexture> src = (id<MTLTexture>)src_texture;
      id<MTLAllocation> alloc =
         src.heap ? (id<MTLAllocation>)src.heap : (id<MTLAllocation>)src;
      [context->residencySet addAllocation:alloc];
   }
}

void
wsi_metal_layer_texture_blit_commit_residency(
   struct wsi_metal_layer_texture_blit_context *context)
{
   @autoreleasepool {
      [context->residencySet commit];
   }
}

void
wsi_metal_layer_signal_event(void *mtl4_command_queue,
   struct wsi_metal_layer_texture_blit_context *context, uint64_t value)
{
   @autoreleasepool {
      id<MTL4CommandQueue> queue = (id<MTL4CommandQueue>)mtl4_command_queue;
      [queue signalEvent:context->event value:value];
   }
}

void
wsi_metal_layer_blit_texture_and_present(
   struct wsi_metal_layer_texture_blit_context *context,
   uint32_t image_index, CAMetalDrawable **drawable_ptr, void *src_texture,
   uint64_t wait_value, void (*completed_handler)(void *),
   void *completed_user_data)
{
   @autoreleasepool {
      id<CAMetalDrawable> drawable = [(id<CAMetalDrawable>)*drawable_ptr autorelease];
      *drawable_ptr = nil;

      struct wsi_metal_blit_slot *slot = &context->slots[image_index];
      id<MTLTexture> src = (id<MTLTexture>)src_texture;

      [slot->allocator reset];
      [slot->commandBuffer beginCommandBufferWithAllocator:slot->allocator];

      MTL4RenderPassDescriptor *pass = [[MTL4RenderPassDescriptor new] autorelease];
      pass.colorAttachments[0].texture = drawable.texture;
      pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
      pass.colorAttachments[0].storeAction = MTLStoreActionStore;

      id<MTL4RenderCommandEncoder> encoder =
         [slot->commandBuffer renderCommandEncoderWithDescriptor:pass];
      if (!encoder) {
         [slot->commandBuffer endCommandBuffer];
         if (completed_handler)
            completed_handler(completed_user_data);
         return;
      }

      [slot->argTable setTexture:src.gpuResourceID atIndex:0];
      [encoder setRenderPipelineState:context->pipeline];
      [encoder setArgumentTable:slot->argTable atStages:MTLRenderStageFragment];
      [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      [encoder endEncoding];
      [slot->commandBuffer endCommandBuffer];

      MTL4CommitOptions *opts = nil;
      if (completed_handler) {
         opts = [[MTL4CommitOptions new] autorelease];
         [opts addFeedbackHandler:^(id<MTL4CommitFeedback> feedback) {
            completed_handler(completed_user_data);
         }];
      }

      [context->commandQueue waitForEvent:context->event value:wait_value];
      [context->commandQueue waitForDrawable:drawable];
      id<MTL4CommandBuffer> cmd = slot->commandBuffer;
      [context->commandQueue commit:&cmd count:1 options:opts];
      [context->commandQueue signalDrawable:drawable];
      [drawable present];
   }
}
#else
struct wsi_metal_layer_texture_blit_context *
wsi_create_metal_layer_texture_blit_context(const CAMetalLayer *metal_layer,
   VkFormat format, uint32_t image_count, bool opaque,
   const struct wsi_metal_layer_texture_blit_context *old_context)
{
   return NULL;
}

void
wsi_destroy_metal_layer_texture_blit_context(
   struct wsi_metal_layer_texture_blit_context *context)
{
}

void
wsi_metal_layer_texture_blit_add_texture(
   struct wsi_metal_layer_texture_blit_context *context, void *src_texture)
{
}

void
wsi_metal_layer_texture_blit_commit_residency(
   struct wsi_metal_layer_texture_blit_context *context)
{
}

void
wsi_metal_layer_signal_event(void *mtl4_command_queue,
   struct wsi_metal_layer_texture_blit_context *context, uint64_t value)
{
}

void
wsi_metal_layer_blit_texture_and_present(
   struct wsi_metal_layer_texture_blit_context *context,
   uint32_t image_index, CAMetalDrawable **drawable_ptr, void *src_texture,
   uint64_t wait_value, void (*completed_handler)(void *),
   void *completed_user_data)
{
}
#endif

void
wsi_metal_layer_make_queue_resident(const CAMetalLayer *metal_layer,
   void *mtl4_command_queue)
{
/* Metal4 was introduced in macOS26 */
#if defined(MAC_OS_VERSION_26_0) && __MAC_OS_X_VERSION_MIN_REQUIRED >= MAC_OS_VERSION_26_0
   @autoreleasepool {
      id<MTL4CommandQueue> queue = (id<MTL4CommandQueue>)mtl4_command_queue;
      [queue addResidencySet:metal_layer.residencySet];
      [metal_layer.residencySet requestResidency];
   }
#endif
}

void
wsi_metal_layer_remove_queue_resident(const CAMetalLayer *metal_layer,
   void *mtl4_command_queue)
{
/* Metal4 was introduced in macOS26 */
#if defined(MAC_OS_VERSION_26_0) && __MAC_OS_X_VERSION_MIN_REQUIRED >= MAC_OS_VERSION_26_0
   @autoreleasepool {
      id<MTL4CommandQueue> queue = (id<MTL4CommandQueue>)mtl4_command_queue;
      [queue removeResidencySet:metal_layer.residencySet];
   }
#endif
}
