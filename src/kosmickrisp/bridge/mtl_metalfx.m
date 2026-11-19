/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 */

#include "mtl_metalfx.h"

#define MESA_LOG_TAG "kk-metalfx"
#include "util/log.h"

#include <Metal/MTL4CommandBuffer.h>
#include <Metal/Metal.h>
#include <MetalFX/MetalFX.h>

#include <dlfcn.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

struct mtl_metalfx_key {
   uint32_t input_width;
   uint32_t input_height;
   uint32_t output_width;
   uint32_t output_height;
   MTLPixelFormat color_format;
   MTLPixelFormat depth_format;
   MTLPixelFormat motion_format;
   MTLPixelFormat output_format;
   bool dynamic;
};

struct mtl_metalfx_entry {
   struct mtl_metalfx_key key;
   id<MTL4FXTemporalScaler> scaler;
   bool failed;
};

struct mtl_metalfx_cache {
   struct mtl_metalfx_entry *entries;
   size_t count;
   size_t capacity;
   id<MTL4FXTemporalScaler> last_scaler;
   uint32_t logged_usage;
};

/* Loaded on first use, so a driver that never upscales never loads MetalFX. */
static Class
metalfx_descriptor_class(void)
{
   static Class cls;
   static dispatch_once_t once;
   dispatch_once(&once, ^{
      dlopen("/System/Library/Frameworks/MetalFX.framework/MetalFX", RTLD_LAZY);
      cls = NSClassFromString(@"MTLFXTemporalScalerDescriptor");
      if (!cls)
         mesa_loge("MetalFX framework/MTLFXTemporalScalerDescriptor unavailable, no scaling");
   });
   return cls;
}

static bool
metalfx_usage_ok(struct mtl_metalfx_cache *c, unsigned role_bit, const char *name,
                 id<MTLTexture> tex, MTLTextureUsage need)
{
   if ((tex.usage & need) == need)
      return true;
   if (!(c->logged_usage & (1u << role_bit))) {
      c->logged_usage |= (1u << role_bit);
      mesa_logw("%s usage 0x%lx lacks 0x%lx, no scaling", name,
                (unsigned long)tex.usage, (unsigned long)need);
   }
   return false;
}

static uint32_t
clamp_content_dim(uint32_t content, uint32_t input_max, uint32_t output_dim,
                  float min_scale, float max_scale)
{
   uint32_t lo = 1;
   uint32_t hi = input_max;
   if (max_scale > 0.0f) {
      uint32_t min_dim = (uint32_t)ceilf((float)output_dim / max_scale);
      if (min_dim > lo)
         lo = min_dim;
   }
   if (min_scale > 0.0f) {
      uint32_t max_dim = (uint32_t)floorf((float)output_dim / min_scale);
      if (max_dim < hi)
         hi = max_dim;
   }
   if (lo > hi)
      return input_max;
   if (content < lo)
      return lo;
   if (content > hi)
      return hi;
   return content;
}

static struct mtl_metalfx_entry *
cache_find(struct mtl_metalfx_cache *c, const struct mtl_metalfx_key *key)
{
   for (size_t i = 0; i < c->count; i++) {
      if (memcmp(&c->entries[i].key, key, sizeof(*key)) == 0)
         return &c->entries[i];
   }
   return NULL;
}

static struct mtl_metalfx_entry *
cache_insert(struct mtl_metalfx_cache *c, const struct mtl_metalfx_key *key,
             id<MTL4FXTemporalScaler> scaler)
{
   if (c->count == c->capacity) {
      size_t new_cap = c->capacity ? c->capacity * 2 : 4;
      struct mtl_metalfx_entry *new_entries =
         realloc(c->entries, new_cap * sizeof(*new_entries));
      if (!new_entries)
         return NULL;
      c->entries = new_entries;
      c->capacity = new_cap;
   }
   struct mtl_metalfx_entry *e = &c->entries[c->count++];
   e->key = *key;
   e->scaler = scaler;
   e->failed = (scaler == nil);
   return e;
}

bool
mtl_metalfx_temporal_encode(struct mtl_metalfx_cache **cache,
                            mtl_device *device, mtl_compiler *compiler,
                            mtl_command_buffer *cmd_buf, mtl_fence *fence,
                            const struct mtl_metalfx_params *p, unsigned n,
                            bool verbose)
{
   @autoreleasepool {
      id<MTLDevice> dev = (id<MTLDevice>)device;
      id<MTLTexture> color = (id<MTLTexture>)p->color;
      id<MTLTexture> depth = (id<MTLTexture>)p->depth;
      id<MTLTexture> motion = (id<MTLTexture>)p->motion;
      id<MTLTexture> output = (id<MTLTexture>)p->output;
      Class cls = metalfx_descriptor_class();
      if (!cls)
         return false;

      if (!*cache) {
         *cache = calloc(1, sizeof(**cache));
         if (!*cache)
            return false;
      }
      struct mtl_metalfx_cache *c = *cache;

      if ((p->out_width && p->out_width != output.width) ||
          (p->out_height && p->out_height != output.height)) {
         mesa_logw_once("requested output %ux%u differs from output texture %lux%lu",
                        p->out_width, p->out_height,
                        (unsigned long)output.width, (unsigned long)output.height);
      }

      const bool dynamic =
         p->content_width != color.width || p->content_height != color.height;

      const struct mtl_metalfx_key key = {
         .input_width = (uint32_t)color.width,
         .input_height = (uint32_t)color.height,
         .output_width = (uint32_t)output.width,
         .output_height = (uint32_t)output.height,
         .color_format = color.pixelFormat,
         .depth_format = depth.pixelFormat,
         .motion_format = motion.pixelFormat,
         .output_format = output.pixelFormat,
         .dynamic = dynamic,
      };

      bool fresh = false;
      struct mtl_metalfx_entry *entry = cache_find(c, &key);
      if (!entry) {
         MTLFXTemporalScalerDescriptor *d = [[cls alloc] init];
         d.inputWidth = key.input_width;
         d.inputHeight = key.input_height;
         d.outputWidth = key.output_width;
         d.outputHeight = key.output_height;
         d.colorTextureFormat = key.color_format;
         d.depthTextureFormat = key.depth_format;
         d.motionTextureFormat = key.motion_format;
         d.outputTextureFormat = key.output_format;
         d.autoExposureEnabled = NO;
         if (dynamic) {
            d.inputContentPropertiesEnabled = YES;
            d.inputContentMinScale = [cls supportedInputContentMinScaleForDevice:dev];
            d.inputContentMaxScale = [cls supportedInputContentMaxScaleForDevice:dev];
         }
         id<MTL4FXTemporalScaler> created =
            [d newTemporalScalerWithDevice:dev compiler:(id<MTL4Compiler>)compiler];
         [d release];
         entry = cache_insert(c, &key, created);
         if (!entry) {
            [created release];
            return false;
         }
         fresh = true;
         if (created) {
            mesa_logi("temporal scaler %ux%u color %lu depth %lu motion %lu -> %ux%u fmt %lu%s: created",
                      key.input_width, key.input_height,
                      (unsigned long)key.color_format,
                      (unsigned long)key.depth_format,
                      (unsigned long)key.motion_format,
                      key.output_width, key.output_height,
                      (unsigned long)key.output_format,
                      dynamic ? " dynamic" : "");
         } else {
            mesa_loge("temporal scaler %ux%u color %lu depth %lu motion %lu -> %ux%u fmt %lu%s: FAILED",
                      key.input_width, key.input_height,
                      (unsigned long)key.color_format,
                      (unsigned long)key.depth_format,
                      (unsigned long)key.motion_format,
                      key.output_width, key.output_height,
                      (unsigned long)key.output_format,
                      dynamic ? " dynamic" : "");
         }
      }

      if (entry->failed || !entry->scaler)
         return false;

      id<MTL4FXTemporalScaler> t = entry->scaler;

      if (!metalfx_usage_ok(c, 0, "color", color, t.colorTextureUsage) ||
          !metalfx_usage_ok(c, 1, "depth", depth, t.depthTextureUsage) ||
          !metalfx_usage_ok(c, 2, "motion", motion, t.motionTextureUsage) ||
          !metalfx_usage_ok(c, 3, "output", output, t.outputTextureUsage))
         return false;

      uint32_t content_w = p->content_width;
      uint32_t content_h = p->content_height;
      if (dynamic) {
         float min_s = [cls supportedInputContentMinScaleForDevice:dev];
         float max_s = [cls supportedInputContentMaxScaleForDevice:dev];
         uint32_t clamped_w =
            clamp_content_dim(content_w, key.input_width, key.output_width, min_s, max_s);
         uint32_t clamped_h =
            clamp_content_dim(content_h, key.input_height, key.output_height, min_s, max_s);
         if (clamped_w != content_w || clamped_h != content_h) {
            mesa_logw_once("clamped dynamic content %ux%u -> %ux%u (scale %.2f..%.2f)",
                           content_w, content_h, clamped_w, clamped_h, min_s, max_s);
            content_w = clamped_w;
            content_h = clamped_h;
         }
      }

      const bool reset = p->reset || fresh || (t != c->last_scaler);
      if (verbose && (n <= 3 || n % 600 == 0)) {
         mesa_logi("temporal #%u content %ux%u jitter (%g,%g) mvscale (%g,%g) reset %d depthReversed %d preExposure %g",
                   n, content_w, content_h, p->jitter_x, p->jitter_y,
                   p->motion_scale_x, p->motion_scale_y, reset, p->depth_reversed,
                   p->pre_exposure);
      }

      t.colorTexture = color;
      t.depthTexture = depth;
      t.motionTexture = motion;
      t.outputTexture = output;
      t.inputContentWidth = content_w;
      t.inputContentHeight = content_h;
      t.jitterOffsetX = p->jitter_x;
      t.jitterOffsetY = p->jitter_y;
      t.motionVectorScaleX = p->motion_scale_x;
      t.motionVectorScaleY = p->motion_scale_y;
      t.preExposure = p->pre_exposure;
      t.reset = reset;
      t.depthReversed = p->depth_reversed;
      t.fence = (id<MTLFence>)fence;
      [t encodeToCommandBuffer:(id<MTL4CommandBuffer>)cmd_buf];
      t.colorTexture = nil;
      t.depthTexture = nil;
      t.motionTexture = nil;
      t.outputTexture = nil;
      c->last_scaler = t;
      return true;
   }
}

void
mtl_metalfx_cache_destroy(struct mtl_metalfx_cache **cache)
{
   if (!cache || !*cache)
      return;
   @autoreleasepool {
      struct mtl_metalfx_cache *c = *cache;
      for (size_t i = 0; i < c->count; i++) {
         [c->entries[i].scaler release];
      }
      free(c->entries);
      free(c);
      *cache = NULL;
   }
}
