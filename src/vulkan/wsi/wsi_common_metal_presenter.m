/*
 * Copyright (c) 2026 Aleksandr Oreshkin
 * SPDX-License-Identifier: MIT
 */

#include "wsi_common_metal_presenter.h"

#include "util/log.h"
#include "util/macros.h"

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <assert.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <stdlib.h>
#include <time.h>

enum slot_state {
   FREE,
   ACQUIRED,
   SUBMITTED,
   READY_LATEST,
   PRESENTING,
};

struct metal_frame {
   uint64_t ready_serial;
   uint64_t present_id;
};

struct metal_slot {
   enum slot_state state;
   bool rendered;
   struct metal_frame frame;
};

/* A drawable can be presented well after its source slot has been reused. */
struct pending_present {
   struct metal_frame frame;
   bool completed;
   bool blit_done;
   struct pending_present *next;
};

/* The presenter keeps this state alive until all notifications have drained.
 * Callbacks never retain the swapchain or the owner of the event and queues. */
@interface MesaWSIMetalState : NSObject {
@public
   pthread_mutex_t mutex;
   pthread_cond_t free_cond;
   pthread_cond_t present_cond;
   uint32_t image_count;
   struct metal_slot slots[WSI_METAL_MAX_IMAGES];
   uint32_t next_index;
   int ready_slot;
   unsigned retry_ms;
   unsigned in_flight_renders;
   unsigned in_flight_blits;
   unsigned in_flight_presents;
   bool initialized;
   bool paused;
   bool busy;
   VkResult status;
   struct pending_present *pending;
   struct pending_present **pending_tail;
   /* The swapchain holds a reference until all callbacks have drained. */
   struct wsi_metal_present_info *present_info;
}
@end

struct wsi_metal_presenter {
   MesaWSIMetalState *state;
   const CAMetalLayer *metal_layer;
   id<MTLCommandQueue> queue;
   id<MTLSharedEvent> render_event;
   dispatch_queue_t listener_queue;
   MTLSharedEventListener *listener;
   id<MTLTexture> textures[WSI_METAL_MAX_IMAGES];
   id<MTLLibrary> library;
   NSMutableDictionary<NSNumber *, id<MTLRenderPipelineState>> *pipelines;
   id<MTLSamplerState> nearest;
   id<MTLSamplerState> linear;
   pthread_t present_thread;
   bool started;
};

/* Darwin supports relative monotonic waits. Keep a single deadline across
 * wakeups and saturate large finite Vulkan timeouts. */
static uint64_t
deadline_after(uint64_t timeout)
{
   uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC);
   return timeout > INT64_MAX - now ? INT64_MAX : now + timeout;
}

static int
wait_until(pthread_cond_t *cond, pthread_mutex_t *mutex, uint64_t deadline)
{
   for (;;) {
      uint64_t now = clock_gettime_nsec_np(CLOCK_MONOTONIC);
      if (now >= deadline)
         return ETIMEDOUT;

      uint64_t remaining = MIN2(deadline - now, 3600ull * 1000000000);
      struct timespec relative = {
         .tv_sec = remaining / 1000000000,
         .tv_nsec = remaining % 1000000000,
      };
      int ret = pthread_cond_timedwait_relative_np(cond, mutex, &relative);
      if (ret != ETIMEDOUT)
         return ret;
   }
}

static bool
stopped(MesaWSIMetalState *state)
{
   return state->status != VK_SUCCESS;
}

static void
stop_locked(MesaWSIMetalState *state, VkResult error)
{
   if (stopped(state))
      return;

   state->status = error;
   wsi_metal_present_error(state->present_info, error);
   pthread_cond_broadcast(&state->free_cond);
   pthread_cond_broadcast(&state->present_cond);
}

static bool
acquire_free_slot(MesaWSIMetalState *state, uint32_t *index)
{
   for (uint32_t i = 0; i < state->image_count; i++) {
      uint32_t candidate = (state->next_index + i) % state->image_count;
      if (state->slots[candidate].state == FREE) {
         state->slots[candidate].state = ACQUIRED;
         state->next_index = (candidate + 1) % state->image_count;
         *index = candidate;
         return true;
      }
   }
   return false;
}

VkResult
wsi_metal_presenter_acquire(struct wsi_metal_presenter *presenter,
                            uint64_t timeout, uint32_t *index)
{
   @autoreleasepool {
      MesaWSIMetalState *state = [presenter->state retain];
      uint64_t deadline = 0;
      VkResult result;

      pthread_mutex_lock(&state->mutex);
      for (;;) {
         if (stopped(state)) {
            result = state->status;
            break;
         }
         if (acquire_free_slot(state, index)) {
            result = VK_SUCCESS;
            break;
         }
         if (!timeout) {
            result = VK_NOT_READY;
            break;
         }

         int ret;
         if (timeout == UINT64_MAX) {
            ret = pthread_cond_wait(&state->free_cond, &state->mutex);
         } else {
            if (!deadline)
               deadline = deadline_after(timeout);
            ret = wait_until(&state->free_cond, &state->mutex, deadline);
         }
         if (ret) {
            result = ret == ETIMEDOUT ? VK_TIMEOUT : VK_ERROR_DEVICE_LOST;
            break;
         }
      }
      pthread_mutex_unlock(&state->mutex);
      [state release];
      return result;
   }
}

void
wsi_metal_presenter_release_images(struct wsi_metal_presenter *presenter,
                                   uint32_t count, const uint32_t *indices)
{
   @autoreleasepool {
      MesaWSIMetalState *state = presenter->state;
      pthread_mutex_lock(&state->mutex);
      for (uint32_t i = 0; i < count; i++) {
         struct metal_slot *slot = &state->slots[indices[i]];
         assert(slot->state == ACQUIRED);
         slot->state = FREE;
      }
      pthread_cond_broadcast(&state->free_cond);
      pthread_mutex_unlock(&state->mutex);
   }
}

static void
discard_frame(MesaWSIMetalState *state, struct metal_frame frame)
{
   if (frame.present_id)
      wsi_metal_release_present_info(state->present_info);
}

/* A single timeline signal may satisfy several notifications. Consume them
 * in serial order even when Metal delivers a later notification first. */
static int
oldest_submission(MesaWSIMetalState *state)
{
   int oldest = -1;
   for (uint32_t i = 0; i < state->image_count; i++) {
      struct metal_slot *slot = &state->slots[i];
      if (slot->state != SUBMITTED)
         continue;
      if (oldest == -1 || slot->frame.ready_serial < state->slots[oldest].frame.ready_serial)
         oldest = i;
   }
   return oldest;
}

static void
publish_frame(MesaWSIMetalState *state, uint32_t index)
{
   pthread_mutex_lock(&state->mutex);
   assert(state->slots[index].state == SUBMITTED);
   state->slots[index].rendered = true;
   int next;
   while ((next = oldest_submission(state)) != -1 && state->slots[next].rendered) {
      struct metal_slot *slot = &state->slots[next];
      if (stopped(state)) {
         discard_frame(state, slot->frame);
         slot->state = FREE;
         continue;
      }

      if (state->ready_slot != -1) {
         struct metal_slot *old = &state->slots[state->ready_slot];
         /* Transfer the old reference if the replacement has no ID of its
          * own. Neither case can advance the visible present ID here. */
         if (slot->frame.present_id)
            discard_frame(state, old->frame);
         slot->frame.present_id = MAX2(old->frame.present_id, slot->frame.present_id);
         old->state = FREE;
      } else {
         /* Replacing a ready frame must not interrupt drawable backoff. */
         pthread_cond_signal(&state->present_cond);
      }
      slot->state = READY_LATEST;
      state->ready_slot = next;
   }
   state->in_flight_renders--;
   pthread_cond_broadcast(&state->free_cond);
   pthread_mutex_unlock(&state->mutex);
}

VkResult
wsi_metal_presenter_submit(struct wsi_metal_presenter *presenter, uint32_t index,
                           uint64_t ready_serial, uint64_t present_id)
{
   @autoreleasepool {
      MesaWSIMetalState *state = presenter->state;
      pthread_mutex_lock(&state->mutex);
      struct metal_slot *slot = &state->slots[index];
      assert(slot->state == ACQUIRED);
      slot->state = SUBMITTED;
      slot->rendered = false;
      slot->frame = (struct metal_frame){ready_serial, present_id};
      state->in_flight_renders++;
      VkResult result = state->status;
      pthread_mutex_unlock(&state->mutex);

      /* The GPU submission already happened, even if the chain was retired. */
      [presenter->render_event notifyListener:presenter->listener
                                      atValue:ready_serial
                                        block:^(id<MTLSharedEvent> event, uint64_t value) {
         @autoreleasepool {
            (void)event;
            (void)value;
            publish_frame(state, index);
         }
      }];
      return result;
   }
}

/* Both callbacks can arrive out of order. Only remove a contiguous prefix,
 * and serialize the ID updates under the same mutex as the list. */
static void
complete_pending(MesaWSIMetalState *state)
{
   while (state->pending && state->pending->completed && state->pending->blit_done) {
      struct pending_present *head = state->pending;
      state->pending = head->next;
      if (!state->pending)
         state->pending_tail = &state->pending;

      if (stopped(state))
         discard_frame(state, head->frame);
      else if (head->frame.present_id)
         wsi_metal_present_complete(state->present_info, head->frame.present_id);
      free(head);
   }
}

static void
finish_present(MesaWSIMetalState *state, struct pending_present *pending)
{
   pthread_mutex_lock(&state->mutex);
   pending->completed = true;
   complete_pending(state);
   pthread_mutex_unlock(&state->mutex);
}

/* Metal can drop an IMMEDIATE frame with a zero presentation time or
 * discard its handler entirely. The command buffer reports GPU failures.
 * Both blocks capture this object. Count the presentation until both blocks
 * are released so their cleanup cannot run after the driver is unloaded. */
@interface MesaWSIMetalNotification : NSObject {
@public
   MesaWSIMetalState *state;
   struct pending_present *pending;
   bool delivered;
}
@end

@implementation MesaWSIMetalNotification
- (void)dealloc
{
   @autoreleasepool {
      if (!delivered)
         finish_present(state, pending);
   }
   /* The presenter owns state until drain_callbacks returns. */
   pthread_mutex_lock(&state->mutex);
   state->in_flight_presents--;
   pthread_cond_broadcast(&state->free_cond);
   pthread_mutex_unlock(&state->mutex);
   [super dealloc];
}
@end

static MesaWSIMetalNotification *
track_drawable(MesaWSIMetalState *state, id<CAMetalDrawable> drawable,
               struct metal_frame frame)
{
   struct pending_present *pending = calloc(1, sizeof(*pending));
   if (!pending)
      return nil;

   MesaWSIMetalNotification *notification = [[MesaWSIMetalNotification alloc] init];
   if (!notification) {
      free(pending);
      return nil;
   }
   notification->state = state;
   notification->pending = pending;
   pending->frame = frame;

   pthread_mutex_lock(&state->mutex);
   *state->pending_tail = pending;
   state->pending_tail = &pending->next;
   state->in_flight_presents++;
   pthread_mutex_unlock(&state->mutex);

   [drawable addPresentedHandler:^(id<MTLDrawable> presented) {
      @autoreleasepool {
         (void)presented;
         notification->delivered = true;
         finish_present(notification->state, notification->pending);
      }
   }];
   return [notification autorelease];
}

static void
finish_blit(MesaWSIMetalState *state, uint32_t index,
            struct pending_present *pending, VkResult result)
{
   pthread_mutex_lock(&state->mutex);
   assert(state->slots[index].state == PRESENTING);
   if (result != VK_SUCCESS)
      stop_locked(state, result);
   if (pending) {
      pending->blit_done = true;
      complete_pending(state);
   } else {
      discard_frame(state, state->slots[index].frame);
   }
   state->slots[index].state = FREE;
   state->in_flight_blits--;
   pthread_cond_broadcast(&state->free_cond);
   pthread_mutex_unlock(&state->mutex);
}

/* Composition is fixed for the lifetime of the presenter. */
static id<MTLLibrary>
new_library(id<MTLDevice> device, bool opaque)
{
   NSString *source = [NSString stringWithFormat:
      @"#include <metal_stdlib>\n"
       "using namespace metal;\n"
       "struct Vertex { float4 position [[position]]; float2 uv; };\n"
       "vertex Vertex fullscreen(uint i [[vertex_id]]) {\n"
       "   float2 uv = float2((i << 1) & 2u, i & 2u);\n"
       "   float2 pos = uv * float2(2, -2) + float2(-1, 1);\n"
       "   return Vertex{float4(pos, 0, 1), uv};\n"
       "}\n"
       "float4 compose(float4 color) {\n"
       "   %@\n"
       "   return color;\n"
       "}\n"
       "fragment float4 copy_color_2d(Vertex in [[stage_in]],\n"
       "                              texture2d<float> src [[texture(0)]],\n"
       "                              sampler filter [[sampler(0)]]) {\n"
       "   return compose(src.sample(filter, in.uv));\n"
       "}\n"
       "fragment float4 copy_color_2d_array(Vertex in [[stage_in]],\n"
       "                                    texture2d_array<float> src [[texture(0)]],\n"
       "                                    sampler filter [[sampler(0)]]) {\n"
       "   return compose(src.sample(filter, in.uv, 0u));\n"
       "}\n", opaque ? @"color.a = 1.0f;" : @""];

   NSError *error = nil;
   id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
   if (!library)
      mesa_loge("Metal presenter shader compilation failed: %s",
                error ? error.localizedDescription.UTF8String : "unknown");
   return library;
}

/* Only the presenter thread accesses this cache. A drawable's format can
 * differ from the layer's format at swapchain creation. */
static id<MTLRenderPipelineState>
get_pipeline(struct wsi_metal_presenter *presenter, MTLPixelFormat format,
             bool is_array)
{
   NSNumber *key = @((format << 1) | is_array);
   id<MTLRenderPipelineState> pipeline = presenter->pipelines[key];
   if (pipeline)
      return pipeline;

   id<MTLLibrary> library = presenter->library;
   NSString *fragment = is_array ? @"copy_color_2d_array" : @"copy_color_2d";
   MTLRenderPipelineDescriptor *desc = [[[MTLRenderPipelineDescriptor alloc] init] autorelease];
   desc.vertexFunction = [[library newFunctionWithName:@"fullscreen"] autorelease];
   desc.fragmentFunction = [[library newFunctionWithName:fragment] autorelease];
   if (!desc.vertexFunction || !desc.fragmentFunction)
      return nil;
   desc.colorAttachments[0].pixelFormat = format;

   NSError *error = nil;
   pipeline = [library.device newRenderPipelineStateWithDescriptor:desc error:&error];
   if (!pipeline) {
      mesa_loge("Metal presenter pipeline creation failed: %s",
                error ? error.localizedDescription.UTF8String : "unknown");
      return nil;
   }
   presenter->pipelines[key] = [pipeline autorelease];
   return pipeline;
}

static id<MTLSamplerState>
new_sampler(id<MTLDevice> device, MTLSamplerMinMagFilter filter)
{
   MTLSamplerDescriptor *desc = [[MTLSamplerDescriptor alloc] init];
   desc.minFilter = filter;
   desc.magFilter = filter;
   desc.sAddressMode = MTLSamplerAddressModeClampToEdge;
   desc.tAddressMode = MTLSamplerAddressModeClampToEdge;
   id<MTLSamplerState> sampler = [device newSamplerStateWithDescriptor:desc];
   [desc release];
   return sampler;
}

static bool
encode_blit(struct wsi_metal_presenter *presenter, id<MTLCommandBuffer> cmd,
            id<MTLTexture> src, id<MTLTexture> dst)
{
   if (!dst)
      return false;

   bool is_array = src.textureType == MTLTextureType2DArray;
   id<MTLRenderPipelineState> pipeline = get_pipeline(presenter, dst.pixelFormat, is_array);
   if (!pipeline)
      return false;

   MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
   pass.colorAttachments[0].texture = dst;
   pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
   pass.colorAttachments[0].storeAction = MTLStoreActionStore;

   id<MTLRenderCommandEncoder> encoder = [cmd renderCommandEncoderWithDescriptor:pass];
   if (!encoder)
      return false;

   bool exact = src.width == dst.width && src.height == dst.height;
   id<MTLSamplerState> sampler = exact ? presenter->nearest : presenter->linear;
   [encoder setRenderPipelineState:pipeline];
   [encoder setFragmentTexture:src atIndex:0];
   [encoder setFragmentSamplerState:sampler atIndex:0];
   [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
   [encoder endEncoding];
   return true;
}

static void
present_frame(struct wsi_metal_presenter *presenter, id<CAMetalDrawable> drawable,
              uint32_t index, struct metal_frame frame)
{
   MesaWSIMetalState *state = presenter->state;
   id<MTLTexture> src = presenter->textures[index];
   id<MTLCommandBuffer> cmd = [presenter->queue commandBuffer];
   if (!cmd) {
      finish_blit(state, index, NULL, VK_ERROR_DEVICE_LOST);
      return;
   }

   [cmd encodeWaitForEvent:presenter->render_event value:frame.ready_serial];
   if (!encode_blit(presenter, cmd, src, drawable.texture)) {
      finish_blit(state, index, NULL, VK_ERROR_DEVICE_LOST);
      return;
   }

   MesaWSIMetalNotification *notification = track_drawable(state, drawable, frame);
   if (!notification) {
      finish_blit(state, index, NULL, VK_ERROR_OUT_OF_HOST_MEMORY);
      return;
   }

   [cmd addCompletedHandler:^(id<MTLCommandBuffer> completed) {
      @autoreleasepool {
         VkResult result = completed.status == MTLCommandBufferStatusError ?
            VK_ERROR_DEVICE_LOST : VK_SUCCESS;
         finish_blit(notification->state, index, notification->pending, result);
      }
   }];
   [cmd presentDrawable:drawable];
   [cmd commit];
}

static bool
wait_for_frame(MesaWSIMetalState *state)
{
   pthread_mutex_lock(&state->mutex);
   while ((state->paused || state->ready_slot == -1) && !stopped(state))
      pthread_cond_wait(&state->present_cond, &state->mutex);
   bool running = !stopped(state);
   state->busy = running;
   pthread_mutex_unlock(&state->mutex);
   return running;
}

static void
present_latest(struct wsi_metal_presenter *presenter)
{
   MesaWSIMetalState *state = presenter->state;

   /* Leave the slot replaceable throughout the potentially blocking call. */
   id<CAMetalDrawable> drawable = [presenter->metal_layer nextDrawable];
   pthread_mutex_lock(&state->mutex);
   if (stopped(state) || state->paused || state->ready_slot == -1) {
      pthread_mutex_unlock(&state->mutex);
      return;
   }
   if (!drawable) {
      uint64_t retry_at = deadline_after(state->retry_ms * 1000000ull);
      state->retry_ms = MIN2(state->retry_ms * 2, 64u);
      wait_until(&state->present_cond, &state->mutex, retry_at);
      pthread_mutex_unlock(&state->mutex);
      return;
   }

   uint32_t index = state->ready_slot;
   struct metal_slot *slot = &state->slots[index];
   assert(slot->state == READY_LATEST);
   struct metal_frame frame = slot->frame;
   state->retry_ms = 8;
   slot->state = PRESENTING;
   state->ready_slot = -1;
   state->in_flight_blits++;
   pthread_mutex_unlock(&state->mutex);

   present_frame(presenter, drawable, index, frame);
}

static void *
present_thread(void *data)
{
   struct wsi_metal_presenter *presenter = data;
   pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
   MesaWSIMetalState *state = presenter->state;
   while (wait_for_frame(state)) {
      @autoreleasepool {
         present_latest(presenter);
      }
      pthread_mutex_lock(&state->mutex);
      state->busy = false;
      pthread_cond_broadcast(&state->free_cond);
      pthread_mutex_unlock(&state->mutex);
   }
   return NULL;
}

void
wsi_metal_presenter_pause(struct wsi_metal_presenter *presenter)
{
   @autoreleasepool {
      MesaWSIMetalState *state = presenter->state;
      pthread_mutex_lock(&state->mutex);
      state->paused = true;
      pthread_cond_signal(&state->present_cond);
      /* Include nextDrawable and the release of its autoreleased result.
       * Render notifications can still replace the ready image while paused. */
      while (state->busy || state->in_flight_blits || state->in_flight_presents)
         pthread_cond_wait(&state->free_cond, &state->mutex);
      pthread_mutex_unlock(&state->mutex);
   }
}

void
wsi_metal_presenter_resume(struct wsi_metal_presenter *presenter)
{
   @autoreleasepool {
      MesaWSIMetalState *state = presenter->state;
      pthread_mutex_lock(&state->mutex);
      state->paused = false;
      pthread_cond_signal(&state->present_cond);
      pthread_mutex_unlock(&state->mutex);
   }
}

void
wsi_metal_presenter_retire(struct wsi_metal_presenter *presenter)
{
   @autoreleasepool {
      MesaWSIMetalState *state = presenter->state;
      pthread_mutex_lock(&state->mutex);
      stop_locked(state, VK_ERROR_OUT_OF_DATE_KHR);
      if (state->ready_slot != -1) {
         struct metal_slot *slot = &state->slots[state->ready_slot];
         discard_frame(state, slot->frame);
         slot->state = FREE;
         state->ready_slot = -1;
      }
      pthread_mutex_unlock(&state->mutex);

      if (presenter->started) {
         pthread_join(presenter->present_thread, NULL);
         presenter->started = false;
      }
   }
}

static void
drain_callbacks(struct wsi_metal_presenter *presenter)
{
   MesaWSIMetalState *state = presenter->state;
   /* A timeout here would allow dlclose while Metal still owns our blocks. */
   pthread_mutex_lock(&state->mutex);
   while (state->in_flight_renders || state->in_flight_blits || state->in_flight_presents)
      pthread_cond_wait(&state->free_cond, &state->mutex);
   assert(!state->pending);
   pthread_mutex_unlock(&state->mutex);
   dispatch_sync(presenter->listener_queue, ^{
      @autoreleasepool {
      }
   });
}

static void
free_presenter(struct wsi_metal_presenter *presenter)
{
   for (uint32_t i = 0; i < WSI_METAL_MAX_IMAGES; i++)
      [presenter->textures[i] release];
   [presenter->linear release];
   [presenter->nearest release];
   [presenter->pipelines release];
   [presenter->library release];
   [presenter->listener release];
   if (presenter->listener_queue)
      dispatch_release(presenter->listener_queue);
   [presenter->render_event release];
   [presenter->queue release];
   [presenter->metal_layer release];
   [presenter->state release];
   free(presenter);
}

void
wsi_metal_presenter_destroy(struct wsi_metal_presenter *presenter)
{
   @autoreleasepool {
      wsi_metal_presenter_retire(presenter);
      drain_callbacks(presenter);
      free_presenter(presenter);
   }
}

static bool
init_metal_resources(struct wsi_metal_presenter *presenter, id<MTLDevice> device,
                     bool opaque, bool is_srgb, void *const *textures)
{
   dispatch_queue_attr_t attr = dispatch_queue_attr_make_with_qos_class(
      DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0);
   presenter->listener_queue = dispatch_queue_create("org.mesa.wsi.metal.ready", attr);
   if (!presenter->listener_queue)
      return false;

   presenter->listener = [[MTLSharedEventListener alloc]
      initWithDispatchQueue:presenter->listener_queue];
   presenter->queue = [device newCommandQueue];
   presenter->library = new_library(device, opaque);
   presenter->pipelines = [[NSMutableDictionary alloc] init];
   presenter->nearest = new_sampler(device, MTLSamplerMinMagFilterNearest);
   presenter->linear = new_sampler(device, MTLSamplerMinMagFilterLinear);
   for (uint32_t i = 0; i < presenter->state->image_count; i++) {
      id<MTLTexture> texture = (id<MTLTexture>)textures[i];
      if (!texture || !(texture.usage & MTLTextureUsageShaderRead) ||
          (texture.textureType != MTLTextureType2D &&
           texture.textureType != MTLTextureType2DArray))
         return false;

      /* Mutable and storage images may have linear backing. Decode sRGB
       * when sampling before the drawable encodes it again on write. */
      MTLPixelFormat format = texture.pixelFormat;
      if (is_srgb && (format == MTLPixelFormatBGRA8Unorm ||
                      format == MTLPixelFormatRGBA8Unorm)) {
         if (!(texture.usage & MTLTextureUsagePixelFormatView))
            return false;
         MTLPixelFormat view_format = format == MTLPixelFormatBGRA8Unorm ?
            MTLPixelFormatBGRA8Unorm_sRGB : MTLPixelFormatRGBA8Unorm_sRGB;
         presenter->textures[i] = [texture newTextureViewWithPixelFormat:view_format];
         if (!presenter->textures[i])
            return false;
      } else {
         presenter->textures[i] = [texture retain];
      }
   }

   return presenter->listener && presenter->queue && presenter->library &&
          presenter->pipelines && presenter->nearest && presenter->linear;
}

VkResult
wsi_metal_presenter_create(const CAMetalLayer *layer, void *device, void *event,
                           bool opaque_composition, bool is_srgb, uint32_t image_count,
                           void *const *textures,
                           struct wsi_metal_present_info *present_info,
                           struct wsi_metal_presenter **out)
{
   assert(image_count && image_count <= WSI_METAL_MAX_IMAGES);
   @autoreleasepool {
      struct wsi_metal_presenter *presenter = calloc(1, sizeof(*presenter));
      if (!presenter)
         return VK_ERROR_OUT_OF_HOST_MEMORY;

      presenter->state = [[MesaWSIMetalState alloc] init];
      if (!presenter->state) {
         free(presenter);
         return VK_ERROR_OUT_OF_HOST_MEMORY;
      }
      presenter->state->image_count = image_count;
      presenter->state->present_info = present_info;
      presenter->metal_layer = [layer retain];
      presenter->render_event = [(id<MTLSharedEvent>)event retain];
      if (!init_metal_resources(presenter, (id<MTLDevice>)device,
                                opaque_composition, is_srgb, textures) ||
          pthread_create(&presenter->present_thread, NULL, present_thread, presenter)) {
         free_presenter(presenter);
         return VK_ERROR_INITIALIZATION_FAILED;
      }
      presenter->started = true;
      *out = presenter;
      return VK_SUCCESS;
   }
}

@implementation MesaWSIMetalState
- (instancetype)init
{
   self = [super init];
   if (!self)
      return nil;

   if (pthread_mutex_init(&mutex, NULL))
      goto fail;
   if (pthread_cond_init(&free_cond, NULL))
      goto fail_mutex;
   if (pthread_cond_init(&present_cond, NULL))
      goto fail_free_cond;

   pending_tail = &pending;
   initialized = true;
   ready_slot = -1;
   retry_ms = 8;
   return self;

fail_free_cond:
   pthread_cond_destroy(&free_cond);
fail_mutex:
   pthread_mutex_destroy(&mutex);
fail:
   [self release];
   return nil;
}

- (void)dealloc
{
   if (initialized) {
      pthread_cond_destroy(&present_cond);
      pthread_cond_destroy(&free_cond);
      pthread_mutex_destroy(&mutex);
   }
   [super dealloc];
}
@end
