/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

#import <QuartzDRI/QDRILayer.h>
#import <QuartzDRI/QDRILayerPrivate.h>

#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <stdatomic.h>

#include <dlfcn.h>
#include <mach/mach.h>
#include <mach/mach_time.h>

/* The private classes are used through these protocols, so that a SDK that declares the classes does not conflict. */
@protocol QDRIHostingToken <NSObject>
- (xpc_object_t)createXPCRepresentation;
@end

@protocol QDRIContext <NSObject>
@property (strong) CALayer *layer;
@property (readonly) id<QDRIHostingToken> hostingToken;
@end

@protocol QDRIContextClass <NSObject>
+ (id<QDRIContext>)contextWithCGSConnection:(uint32_t)cid options:(nullable NSDictionary *)options;
@end

/* The classes of the host side, also private. */
@protocol QDRIHostingTokenClass <NSObject>
+ (nullable id)tokenFromXPCRepresentation:(xpc_object_t)representation error:(NSError **)error;
@end

@protocol QDRIHostedContent <NSObject>
- (void)setHostingToken:(id)token;
@optional
- (void)setNeedsAuthoritativeHostingToken;
@end

/* The textures of the last surfaces that the client presented.  A ring is small, and one texture for each buffer
 * saves a creation for each frame.
 */
#define TEXTURE_CACHE_MAX 8

/* The longest wait for a drawable.  A layer with displaySync waits for the display for a frame, so a wait of a few
 * frames is normal.  A wait for longer means that the window server holds the drawables.  The default is for a layer
 * without a display, and a display sets two and a half of its periods. */
#define DRAWABLE_TIMEOUT_DEFAULT 0.05

static uint32_t
main_connection_id(void)
{
   typedef uint32_t (*connection_fn)(void);
   static connection_fn fn;
   static dispatch_once_t once;

   dispatch_once(&once, ^{
      fn = (connection_fn) dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
   });
   return fn != NULL ? fn() : 0;
}

static Class<QDRIContextClass>
context_class(void)
{
   Class cls = NSClassFromString(@"CAContext");

   if (cls == Nil || ![cls respondsToSelector:@selector(contextWithCGSConnection:options:)])
      return Nil;
   return cls;
}

static BOOL
hosting_token_available(id<QDRIContext> context)
{
   return [context respondsToSelector:@selector(hostingToken)] &&
          [NSClassFromString(@"CAHostingToken") instancesRespondToSelector:@selector(createXPCRepresentation)];
}

/* Return the shortest time between two refreshes of the display in nanoseconds, or 0 if the system does not tell.  A
 * display with a variable rate reports a refresh rate of 0 for its mode.  The nominal period of a display link is the
 * only public answer for it, and CVDisplayLink is deprecated for a display link that drives drawing, not for this.
 */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static uint64_t
refresh_period_ns(uint32_t display)
{
   CGDisplayModeRef mode = CGDisplayCopyDisplayMode(display);
   double rate = mode != NULL ? CGDisplayModeGetRefreshRate(mode) : 0;
   uint64_t period = 0;

   if (mode != NULL)
      CGDisplayModeRelease(mode);

   if (rate > 0)
      return (uint64_t) (1e9 / rate);

   CVDisplayLinkRef link;

   if (CVDisplayLinkCreateWithCGDisplay(display, &link) == kCVReturnSuccess) {
      CVTime nominal = CVDisplayLinkGetNominalOutputVideoRefreshPeriod(link);

      if (!(nominal.flags & kCVTimeIsIndefinite) && nominal.timeValue > 0 && nominal.timeScale > 0)
         period = (uint64_t) (1e9 * nominal.timeValue / nominal.timeScale);
      CVDisplayLinkRelease(link);
   }
   return period;
}
#pragma clang diagnostic pop

@implementation QDRILayerHost {
   NSLock *_lock;
   id<QDRIContext> _context;
   CALayer *_root;
   CAMetalLayer *_metalLayer;
   id<MTLCommandQueue> _queue;
   /* Keyed by IOSurfaceGetID().  A surface that a ring replaced never gets the same ID again. */
   NSMutableDictionary<NSNumber *, id<MTLTexture>> *_textures;
   NSUInteger _width, _height;
   NSUInteger _pixelScale;
   /* The drawables that a present took and the window server has not shown or dropped yet.  Atomic, and not under
    * _lock: setting drawableSize runs the handlers of the pending drawables on the thread that holds _lock. */
   _Atomic NSUInteger _drawablesPending;
   /* The display of the window, and the shortest time between two presents.  _nextPresent is the earliest time of the
    * next present, in mach absolute time units.  Only the thread that presents touches it. */
   uint32_t _displayID;
   uint64_t _periodMach;
   uint64_t _nextPresent;
   /* The longest wait for a drawable, and the queue that waits for it.  _drawableWaiting is set while a request for a
    * drawable has not returned.  The window server holds the drawables of a window that nobody sees, and the request
    * then waits for a second. */
   NSTimeInterval _drawableTimeout;
   dispatch_queue_t _drawableQueue;
   BOOL _drawableWaiting;
}

+ (BOOL)supported
{
   id<MTLDevice> device = MTLCreateSystemDefaultDevice();
   Class<QDRIContextClass> cls = context_class();

   if (device == nil || cls == Nil || NSClassFromString(@"CAHostingToken") == Nil || main_connection_id() == 0)
      return NO;
   return YES;
}

- (instancetype)initWithWidth:(NSUInteger)width height:(NSUInteger)height
{
   self = [super init];
   if (self == nil)
      return nil;

   Class<QDRIContextClass> cls = context_class();
   id<MTLDevice> device = MTLCreateSystemDefaultDevice();
   uint32_t cid = main_connection_id();

   if (width == 0 || height == 0 || cls == Nil || device == nil || cid == 0)
      return nil;

   _lock = [[NSLock alloc] init];
   _drawableQueue = dispatch_queue_create("org.freedesktop.mesa.QDRILayerHost.drawable", DISPATCH_QUEUE_SERIAL);
   _drawableTimeout = DRAWABLE_TIMEOUT_DEFAULT;
   _textures = [NSMutableDictionary dictionary];
   _width = width;
   _height = height;
   _pixelScale = 1;
   _queue = [device newCommandQueue];

   /* The factory returns the context autoreleased.  Without a pool of its own, the pool of the caller would keep the
    * context alive after -invalidate, and the window server would keep the hosted content. */
   @autoreleasepool {
      _context = [cls contextWithCGSConnection:cid options:nil];
   }
   if (_queue == nil || _context == nil || !hosting_token_available(_context))
      return nil;

   /* The window shows the layer opaque.  Blits need a drawable that is not framebuffer only.  displaySync makes
    * nextDrawable wait for the display.  The window server decides which display, and it can pick a faster one than
    * the display of the window, so a present also keeps to the refresh period of that display (-setDisplayID:).
    */
   _metalLayer = [CAMetalLayer layer];
   _metalLayer.device = device;
   _metalLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
   _metalLayer.framebufferOnly = NO;
   _metalLayer.opaque = YES;
   _metalLayer.anchorPoint = CGPointZero;
   if ([_metalLayer respondsToSelector:@selector(setDisplaySyncEnabled:)])
      _metalLayer.displaySyncEnabled = YES;

   _root = [CALayer layer];
   _root.anchorPoint = CGPointZero;
   _root.masksToBounds = YES;
   [_root addSublayer:_metalLayer];
   [self applySizeLocked];
   _context.layer = _root;

   /* The window server must know the context before a server asks for its token. */
   [CATransaction flush];
   return self;
}

- (void)dealloc
{
   [self invalidate];
}

- (NSUInteger)width
{
   [_lock lock];
   NSUInteger width = _width;
   [_lock unlock];
   return width;
}

- (NSUInteger)height
{
   [_lock lock];
   NSUInteger height = _height;
   [_lock unlock];
   return height;
}

/* The caller holds the lock, or has the only reference.  The size of the layer in points is its size in pixels divided
 * by the scale, and the drawable keeps the size in pixels.
 */
- (void)applySizeLocked
{
   CGFloat scale = (CGFloat) _pixelScale;
   CGRect bounds = CGRectMake(0, 0, _width / scale, _height / scale);

   [CATransaction begin];
   [CATransaction setDisableActions:YES];
   _root.bounds = bounds;
   _metalLayer.contentsScale = scale;
   _metalLayer.frame = bounds;
   _metalLayer.drawableSize = CGSizeMake(_width, _height);
   [CATransaction commit];
}

/* The token as an xpc object, or NULL when the system cannot make one. */
- (nullable xpc_object_t)copyHostingToken
{
   [_lock lock];
   id<QDRIContext> context = _context;
   [_lock unlock];

   return [context.hostingToken createXPCRepresentation];
}

- (BOOL)registerWithRegistry:(QDRIRegistry *)registry
                     timeout:(NSTimeInterval)timeout
                      cookie:(QDRICookie *)cookie
                       error:(NSError **)error
{
   xpc_object_t token = [self copyHostingToken];

   if (token == NULL) {
      if (error != NULL)
         *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorUnavailable
                                              description:@"the layer has no hosting token"];
      return NO;
   }
   return [(registry ?: QDRIRegistry.shared) registerObject:token timeout:timeout cookie:cookie error:error];
}

- (void)registerWithRegistry:(QDRIRegistry *)registry
                     timeout:(NSTimeInterval)timeout
                       queue:(dispatch_queue_t)queue
                  completion:(QDRIRegistryRegisterHandler)completion
{
    xpc_object_t token = [self copyHostingToken];

    if (token == NULL) {
        NSError *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorUnavailable
                                                description:@"the layer has no hosting token"];

        dispatch_async(queue, ^{ completion((QDRICookie){{0}}, error); });
        return;
    }
    [(registry ?: QDRIRegistry.shared) registerObject:token timeout:timeout queue:queue completion:completion];
}

- (void)resizeToWidth:(NSUInteger)width height:(NSUInteger)height
{
   if (width == 0 || height == 0)
      return;

   [_lock lock];
   BOOL changed = _root != nil && (width != _width || height != _height);
   if (changed) {
      _width = width;
      _height = height;
      [self applySizeLocked];
      [_textures removeAllObjects];
   }
   [_lock unlock];

   if (changed)
      [CATransaction flush];
}

- (NSUInteger)pixelScale
{
   [_lock lock];
   NSUInteger scale = _pixelScale;
   [_lock unlock];
   return scale;
}

- (void)setPixelScale:(NSUInteger)scale
{
   if (scale == 0)
      scale = 1;

   [_lock lock];
   BOOL changed = _root != nil && scale != _pixelScale;
   if (changed) {
      _pixelScale = scale;
      [self applySizeLocked];
   }
   [_lock unlock];

   if (changed)
      [CATransaction flush];
}

- (NSTimeInterval)drawableTimeout
{
   [_lock lock];
   NSTimeInterval timeout = _drawableTimeout;
   [_lock unlock];
   return timeout;
}

- (void)setDrawableTimeout:(NSTimeInterval)timeout
{
   [_lock lock];
   _drawableTimeout = timeout;
   [_lock unlock];
}

- (uint32_t)displayID
{
   [_lock lock];
   uint32_t display = _displayID;
   [_lock unlock];
   return display;
}

- (void)setDisplayID:(uint32_t)display
{
   [_lock lock];
   BOOL changed = display != _displayID;
   [_lock unlock];

   if (!changed)
      return;

   /* The lookup can take a moment, so it runs outside the lock. */
   uint64_t period = display != 0 ? refresh_period_ns(display) : 0;
   mach_timebase_info_data_t timebase;

   mach_timebase_info(&timebase);
   [_lock lock];
   _displayID = display;
   /* The period is 2% short.  A present that waits a whole period lands just after a refresh at times, and the display
    * then shows the frame one refresh late.  The vsync of the layer sets the rate when the window server paces it, so
    * the margin only matters when it does not. */
   _periodMach = (period - period / 50) * timebase.denom / timebase.numer;
   _drawableTimeout = period != 0 ? MAX(2.5 * (double) period / 1e9, 0.02) : DRAWABLE_TIMEOUT_DEFAULT;
   [_lock unlock];
}

/* Wait until the display of the window can show another frame.  The window server can sample the layer at the rate of
 * a faster display, and the frames that this skips only cost work.  Do not hold the lock. */
- (void)waitForRefresh
{
   [_lock lock];
   uint64_t period = _periodMach;
   [_lock unlock];

   if (period == 0) {
      _nextPresent = 0;
      return;
   }

   uint64_t now = mach_absolute_time();
   uint64_t start = MAX(now, _nextPresent);

   if (start > now)
      mach_wait_until(start);
   _nextPresent = start + period;
}

/* The caller holds the lock.  Return a texture that wraps the surface, or nil when Metal cannot. */
- (id<MTLTexture>)textureForSurfaceLocked:(IOSurfaceRef)surface
{
   NSNumber *key = @(IOSurfaceGetID(surface));
   id<MTLTexture> texture = _textures[key];

   if (texture != nil)
      return texture;

   /* Metal aborts the process for a pitch that it cannot wrap.  The caller copies such a surface instead. */
   NSUInteger alignment = [_metalLayer.device minimumLinearTextureAlignmentForPixelFormat:MTLPixelFormatBGRA8Unorm];

   if (alignment == 0 || IOSurfaceGetBytesPerRow(surface) % alignment != 0)
      return nil;

   MTLTextureDescriptor *desc =
      [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                         width:IOSurfaceGetWidth(surface)
                                                        height:IOSurfaceGetHeight(surface)
                                                     mipmapped:NO];
   desc.usage = MTLTextureUsageShaderRead;
   texture = [_metalLayer.device newTextureWithDescriptor:desc iosurface:surface plane:0];
   if (texture == nil)
      return nil;

   if (_textures.count >= TEXTURE_CACHE_MAX)
      [_textures removeAllObjects];
   _textures[key] = texture;
   return texture;
}

/* Metal cannot wrap every pitch that a client chose.  A buffer over the memory of such a surface has no pitch rule, and
 * the blit reads rows from it.  The memory of an IOSurface is whole pages.
 */
- (id<MTLBuffer>)bufferForSurfaceLocked:(IOSurfaceRef)surface
{
   void *base = IOSurfaceGetBaseAddress(surface);
   size_t length = IOSurfaceGetAllocSize(surface);
   size_t page = (size_t) getpagesize();

   if (base == NULL || ((uintptr_t) base % page) != 0 || length % page != 0)
      return nil;

   return [_metalLayer.device newBufferWithBytesNoCopy:base
                                                length:length
                                               options:MTLResourceStorageModeShared
                                           deallocator:nil];
}

/* Return the next drawable, or nil when the window server holds them all.  The call waits for the timeout at most.  The
 * request that ran out of time stays on its queue, and a drawable that it gets late goes back unused.  Another call
 * does not queue a second request behind it, so a window that nobody sees costs one short wait, and then the frames
 * drop at once until the window server returns a drawable. */
- (id<CAMetalDrawable>)nextDrawableOfLayer:(CAMetalLayer *)layer
{
   [_lock lock];
   NSTimeInterval timeout = _drawableTimeout;
   BOOL waiting = _drawableWaiting;

   if (!waiting)
      _drawableWaiting = YES;
   [_lock unlock];

   if (waiting)
      return nil;

   NSLock *box = [[NSLock alloc] init];
   dispatch_semaphore_t done = dispatch_semaphore_create(0);
   __block id<CAMetalDrawable> result = nil;
   __block BOOL abandoned = NO;

   dispatch_async(_drawableQueue, ^{
      id<CAMetalDrawable> drawable = [layer nextDrawable];

      [box lock];
      if (!abandoned)
         result = drawable;
      [box unlock];

      [self->_lock lock];
      self->_drawableWaiting = NO;
      [self->_lock unlock];
      dispatch_semaphore_signal(done);
   });

   if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, (int64_t) (timeout * NSEC_PER_SEC))) != 0) {
      [box lock];
      abandoned = result == nil;
      [box unlock];
   }

   [box lock];
   id<CAMetalDrawable> drawable = result;
   [box unlock];
   return drawable;
}

- (BOOL)presentIOSurface:(IOSurfaceRef)surface handler:(QDRILayerHostPresentHandler)handler
{
   if (surface == NULL || IOSurfaceGetPixelFormat(surface) != 'BGRA')
      return NO;

   [_lock lock];
   CAMetalLayer *layer = _metalLayer;
   id<MTLCommandQueue> queue = _queue;
   /* The layer has maximumDrawableCount drawables, and the window server holds the one on screen.  When the others wait
    * for a window server that does not show them, as for a window that is hidden, nextDrawable blocks for a second.
    * The frame is dropped instead.  The present handlers of the drawables count the pending ones.
    */
   NSUInteger drawable_count = 3;
   if (@available(macOS 10.13.2, *)) {
      if (layer != nil)
         drawable_count = (NSUInteger) layer.maximumDrawableCount;
   }
   BOOL stalled = layer != nil && atomic_load_explicit(&_drawablesPending, memory_order_relaxed) + 1 >= drawable_count;
   id<MTLTexture> source = (layer != nil && !stalled) ? [self textureForSurfaceLocked:surface] : nil;
   id<MTLBuffer> buffer = (layer != nil && !stalled && source == nil) ? [self bufferForSurfaceLocked:surface] : nil;
   [_lock unlock];
   if (source == nil && buffer == nil)
      return NO;

   /* This waits for the display.  It must not hold the lock, because a resize takes the lock from the event thread. */
   [self waitForRefresh];
   id<CAMetalDrawable> drawable = [self nextDrawableOfLayer:layer];
   id<MTLCommandBuffer> commands = drawable != nil ? [queue commandBuffer] : nil;
   id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];

   if (blit == nil)
      return NO;

   id<MTLTexture> target = drawable.texture;
   size_t width = MIN(IOSurfaceGetWidth(surface), target.width);
   size_t height = MIN(IOSurfaceGetHeight(surface), target.height);

   if (source != nil) {
      [blit copyFromTexture:source
                sourceSlice:0
                sourceLevel:0
               sourceOrigin:MTLOriginMake(0, 0, 0)
                 sourceSize:MTLSizeMake(width, height, 1)
                  toTexture:target
           destinationSlice:0
           destinationLevel:0
          destinationOrigin:MTLOriginMake(0, 0, 0)];
   }
   else {
      size_t stride = IOSurfaceGetBytesPerRow(surface);

      [blit copyFromBuffer:buffer
              sourceOffset:0
         sourceBytesPerRow:stride
       sourceBytesPerImage:stride * IOSurfaceGetHeight(surface)
                sourceSize:MTLSizeMake(width, height, 1)
                 toTexture:target
          destinationSlice:0
          destinationLevel:0
         destinationOrigin:MTLOriginMake(0, 0, 0)];
   }
   [blit endEncoding];

   /* The texture keeps the surface alive.  A buffer over its memory does not, so the handler holds the surface. */
   CFRetain(surface);
   QDRILayerHostPresentHandler copy = [handler copy];
   [commands addCompletedHandler:^(id<MTLCommandBuffer> done) {
      if (copy != nil)
         copy(done.status == MTLCommandBufferStatusCompleted);
      CFRelease(surface);
   }];
   /* Before macOS 10.15.4 nothing tells when a drawable is shown, and the count stays at 0. */
   if (@available(macOS 10.15.4, *)) {
      atomic_fetch_add_explicit(&_drawablesPending, 1, memory_order_relaxed);
      [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
         atomic_fetch_sub_explicit(&self->_drawablesPending, 1, memory_order_relaxed);
      }];
   }
   [commands presentDrawable:drawable];
   [commands commit];
   return YES;
}

- (void)invalidate
{
   [_lock lock];
   id<QDRIContext> context = _context;
   _context = nil;
   [_textures removeAllObjects];
   _metalLayer = nil;
   _root = nil;
   _displayID = 0;
   _periodMach = 0;
   [_lock unlock];

   /* Without a layer the context goes away, and the window server drops what the server hosted.  The flush makes the
    * window server see it now, and not at the next turn of a run loop that this process may not have. */
   context.layer = nil;
   [CATransaction flush];
}

@end


/* The class that shows a hosted layer in the compositor of a process. */

@interface QDRIHostedLayer ()
- (nullable instancetype)initWithHostingToken:(xpc_object_t)token error:(NSError **)error;
@end

@implementation QDRIHostedLayer {
   NSLock *_lock;
   xpc_object_t _token;
   CALayer *_container;
   CALayer *_content;
   dispatch_source_t _deathSource;
   BOOL _valid;
   void (^_handler)(QDRIHostedLayer *);
   dispatch_queue_t _handlerQueue;
}

+ (BOOL)supported
{
   Class host = NSClassFromString(@"CALayerHost");
   Class token = NSClassFromString(@"CAHostingToken");

   return host != Nil && token != Nil && [host instancesRespondToSelector:@selector(setHostingToken:)] &&
          [token respondsToSelector:@selector(tokenFromXPCRepresentation:error:)];
}

+ (instancetype)hostedLayerWithHostingToken:(xpc_object_t)token error:(NSError **)error
{
   QDRIHostedLayer *layer = [[self alloc] initWithHostingToken:token error:error];

   return layer;
}

- (instancetype)initWithHostingToken:(xpc_object_t)token error:(NSError **)error
{
   self = [super init];
   if (self == nil)
      return nil;

   if (!QDRIHostedLayer.supported || token == NULL || xpc_get_type(token) != XPC_TYPE_DICTIONARY) {
      if (error != NULL)
         *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorBadRequest
                                              description:@"this system cannot host this token"];
      return nil;
   }

   NSError *decode_error = nil;
   id decoded = [(Class<QDRIHostingTokenClass>) NSClassFromString(@"CAHostingToken")
                    tokenFromXPCRepresentation:token error:&decode_error];

   if (decoded == nil) {
      if (error != NULL)
         *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorBadRequest
                                              description:decode_error.localizedDescription ?: @"bad hosting token"];
      return nil;
   }

   _lock = [[NSLock alloc] init];
   _token = token;
   _valid = YES;

   _content = [[NSClassFromString(@"CALayerHost") alloc] init];
   _content.anchorPoint = CGPointZero;
   id<QDRIHostedContent> content = (id<QDRIHostedContent>) _content;

   [content setHostingToken:decoded];
   if ([content respondsToSelector:@selector(setNeedsAuthoritativeHostingToken)])
      [content setNeedsAuthoritativeHostingToken];

   _container = [CALayer layer];
   _container.anchorPoint = CGPointZero;
   _container.masksToBounds = YES;
   [_container addSublayer:_content];

   /* The token holds a send right to the port of the context.  The port dies with the context, and that is the one
    * public sign that the client is gone. */
   mach_port_t port = xpc_dictionary_copy_mach_send(token, "p");

   if (port != MACH_PORT_NULL) {
      __weak QDRIHostedLayer *weak_self = self;

      _deathSource = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_SEND, port, DISPATCH_MACH_SEND_DEAD,
                                            dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0));
      dispatch_source_set_event_handler(_deathSource, ^{
         [weak_self clientDied];
      });
      dispatch_source_set_cancel_handler(_deathSource, ^{
         mach_port_deallocate(mach_task_self(), port);
      });
      dispatch_resume(_deathSource);
   }
   return self;
}

- (void)dealloc
{
   if (_deathSource != nil)
      dispatch_source_cancel(_deathSource);
}

- (void)clientDied
{
   void (^handler)(QDRIHostedLayer *);
   dispatch_queue_t queue;

   [_lock lock];
   handler = _handler;
   queue = _handlerQueue;
   _handler = nil;
   _valid = NO;
   [_lock unlock];

   [self removeContent];
   if (handler != nil)
      dispatch_async(queue, ^{ handler(self); });
}

- (void)removeContent
{
   CALayer *content = _content;

   [CATransaction begin];
   [CATransaction setDisableActions:YES];
   [content removeFromSuperlayer];
   [CATransaction commit];
}

- (xpc_object_t)hostingToken
{
   return _token;
}

- (CALayer *)layer
{
   return _container;
}

- (CGRect)frame
{
   return _container.frame;
}

- (void)setFrame:(CGRect)frame
{
   [CATransaction begin];
   [CATransaction setDisableActions:YES];
   _container.frame = frame;
   [CATransaction commit];
}

- (BOOL)isValid
{
   [_lock lock];
   BOOL valid = _valid;
   [_lock unlock];
   return valid;
}

- (void)setInvalidationHandler:(void (^)(QDRIHostedLayer *))handler queue:(dispatch_queue_t)queue
{
   [_lock lock];
   BOOL valid = _valid;

   _handler = valid ? [handler copy] : nil;
   _handlerQueue = queue;
   [_lock unlock];

   if (!valid && handler != nil)
      dispatch_async(queue, ^{ handler(self); });
}

- (void)invalidate
{
   [_lock lock];
   _valid = NO;
   _handler = nil;
   [_lock unlock];

   if (_deathSource != nil) {
      dispatch_source_cancel(_deathSource);
      _deathSource = nil;
   }
   [self removeContent];
}

@end

@implementation QDRIRegistry (Layer)

- (nullable xpc_object_t)fetchHostingTokenForCookie:(QDRICookie)cookie
                                            timeout:(NSTimeInterval)timeout
                                              error:(NSError **)error
{
   xpc_object_t token = [self fetchObjectForCookie:cookie timeout:timeout error:error];

   if (token != NULL && xpc_get_type(token) != XPC_TYPE_DICTIONARY) {
      if (error != NULL)
         *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorBadRequest
                                              description:@"the registered object is not a hosting token"];
      return NULL;
   }
   return token;
}

- (QDRIHostedLayer *)fetchHostedLayerForCookie:(QDRICookie)cookie
                                            timeout:(NSTimeInterval)timeout
                                              error:(NSError **)error
{
   xpc_object_t token = [self fetchHostingTokenForCookie:cookie timeout:timeout error:error];

   return token != NULL ? [QDRIHostedLayer hostedLayerWithHostingToken:token error:error] : nil;
}

@end
