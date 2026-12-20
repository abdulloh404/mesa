/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

#import <QuartzDRI/QDRIRing.h>

#import <QuartzDRI/QDRIIOSurface.h>

#import <os/log.h>

#include <pthread.h>
#include <stdatomic.h>
#include <time.h>

const NSUInteger QDRIRingMaximumBufferCount = 16;

/* The rings that take events.  A handler of an event runs with the display lock of Xlib held, so it takes only these
 * locks, and no code calls into Xlib or the window server while it holds one.  The list lock comes before the lock of
 * a ring. */
static pthread_mutex_t list_lock = PTHREAD_MUTEX_INITIALIZER;
static __unsafe_unretained QDRIRing *list_head;
static uint64_t generation_counter;

/* Counts the events that no ring took, so each ring asks the server for the geometry once after one. */
static atomic_uint lost_generation;

@interface QDRIRing () {
@public
   __unsafe_unretained QDRIRing *_listNext;
}
@end

@implementation QDRIRing {
   const void *_owner;
   BOOL _tight;
   NSUInteger _width, _height, _count;
   uint64_t _generation;
   IOSurfaceRef _surfaces[16];
   BOOL _inList;

   /* _lock protects the fields below.  The handlers of events take only _lock. */
   pthread_mutex_t _lock;
   pthread_cond_t _idle;
   unsigned int _uid;
   unsigned int _uidPrevious;    /* the uid that a resize replaced, for the events that were on the wire */
   BOOL _busy[16];
   NSUInteger _next;

   /* The time that the server needs from the take of a buffer to its idle event, the longest of the recent ones in
    * seconds, and the time of the take of each buffer.  _latencySamples counts the events that fed it. */
   uint64_t _busySince[16];
   double _latency;
   NSUInteger _latencySamples;

   /* The window size that the server reported.  _geometryWanted is set when an event did not carry the size, and
    * _lostSeen is the value of lost_generation that this ring has handled. */
   NSUInteger _windowWidth, _windowHeight;
   BOOL _geometryWanted;
   unsigned int _lostSeen;
   uint64_t _events;

   /* The layer that presents the ring to the window server, or nil.  _epoch counts the sizes and the stolen
    * buffers, so that the handler of an older present does not free a buffer that was handed out again.  _inflight
    * counts the presents that the GPU has not finished.  The display and the scale of the last event wait in _pending*
    * for the next present. */
   QDRILayerHost *_layerHost;

   /* The registration that is under way, for a client that must not block.  _registrationToken names the
    * registration, so that the answer of an abandoned one finds it gone. */
   QDRIRingRegistrationState _registrationState;
   uint64_t _registrationToken;
   QDRICookie _registrationCookie;
   NSError *_registrationError;
   QDRILayerHost *_registrationHost;
   QDRIRegistry *_registrationRegistry;
   QDRIRegistry *_cookieRegistry;     /* the registry of the last registration, for -discardCookie: */

   uint64_t _epoch;
   NSUInteger _inflight;
   BOOL _displayPending;
   unsigned int _pendingDisplay, _pendingScale;
}

static IOSurfaceRef
create_surface(NSUInteger width, NSUInteger height, BOOL tight)
{
   size_t row = width * 4;
   size_t pitch = tight ? row : IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, row);
   NSDictionary *props = @{
      (id) kIOSurfaceWidth: @(width),
      (id) kIOSurfaceHeight: @(height),
      (id) kIOSurfaceBytesPerElement: @4,
      (id) kIOSurfaceBytesPerRow: @(pitch),
      (id) kIOSurfacePixelFormat: @((uint32_t) 'BGRA'),
   };

   return IOSurfaceCreate((__bridge CFDictionaryRef) props);
}

static BOOL
create_surfaces(NSUInteger width, NSUInteger height, NSUInteger count, BOOL tight, IOSurfaceRef *surfaces)
{
   for (NSUInteger i = 0; i < count; i++) {
      surfaces[i] = create_surface(width, height, tight);
      if (surfaces[i] == NULL) {
         while (i-- > 0)
            CFRelease(surfaces[i]);
         return NO;
      }
   }
   return YES;
}

- (instancetype)initWithOwner:(const void *)owner
                        width:(NSUInteger)width
                       height:(NSUInteger)height
                  bufferCount:(NSUInteger)count
                tightlyPacked:(BOOL)tightlyPacked
{
   self = [super init];
   if (self == nil)
      return nil;

   if (width == 0 || height == 0 || width > 0x7fffffff || height > 0x7fffffff || count == 0 ||
       count > QDRIRingMaximumBufferCount)
      return nil;

   _owner = owner;
   _tight = tightlyPacked;
   _width = _windowWidth = width;
   _height = _windowHeight = height;
   _count = count;
   pthread_mutex_init(&_lock, NULL);
   pthread_cond_init(&_idle, NULL);

   if (!create_surfaces(width, height, count, tightlyPacked, _surfaces)) {
      _count = 0;
      return nil;
   }

   _lostSeen = atomic_load(&lost_generation);

   pthread_mutex_lock(&list_lock);
   _generation = ++generation_counter;
   _listNext = list_head;
   list_head = self;
   _inList = YES;
   pthread_mutex_unlock(&list_lock);

   return self;
}

- (void)dealloc
{
   [self removeFromList];
   if (_surfaces[0] != NULL) {
      for (NSUInteger i = 0; i < _count; i++)
         CFRelease(_surfaces[i]);
   }
   pthread_mutex_destroy(&_lock);
   pthread_cond_destroy(&_idle);
}

- (void)removeFromList
{
   pthread_mutex_lock(&list_lock);
   if (_inList) {
      for (__unsafe_unretained QDRIRing **p = &list_head; *p != nil; p = &(*p)->_listNext) {
         if (*p == self) {
            *p = _listNext;
            break;
         }
      }
      _inList = NO;
   }
   pthread_mutex_unlock(&list_lock);
}

- (const void *)owner
{
   return _owner;
}

- (NSUInteger)width
{
   pthread_mutex_lock(&_lock);
   NSUInteger width = _width;
   pthread_mutex_unlock(&_lock);
   return width;
}

- (NSUInteger)height
{
   pthread_mutex_lock(&_lock);
   NSUInteger height = _height;
   pthread_mutex_unlock(&_lock);
   return height;
}

- (NSUInteger)bufferCount
{
   return _count;
}

- (uint64_t)generation
{
   pthread_mutex_lock(&list_lock);
   uint64_t generation = _generation;
   pthread_mutex_unlock(&list_lock);
   return generation;
}

- (IOSurfaceRef)surfaceAtIndex:(NSUInteger)index
{
   pthread_mutex_lock(&_lock);
   IOSurfaceRef surface = index < _count ? _surfaces[index] : NULL;
   pthread_mutex_unlock(&_lock);
   return surface;
}

- (BOOL)resizeSurfacesToWidth:(NSUInteger)width height:(NSUInteger)height
{
   IOSurfaceRef surfaces[16];

   if (width == 0 || height == 0 || width > 0x7fffffff || height > 0x7fffffff ||
       !create_surfaces(width, height, _count, _tight, surfaces))
      return NO;

   pthread_mutex_lock(&list_lock);
   _generation = ++generation_counter;
   pthread_mutex_unlock(&list_lock);

   /* The pending cookie names the old surfaces. */
   [self abandonRegistration];

   pthread_mutex_lock(&_lock);
   for (NSUInteger i = 0; i < _count; i++) {
      CFRelease(_surfaces[i]);
      _surfaces[i] = surfaces[i];
      _busy[i] = NO;
   }
   _next = 0;
   _epoch++;
   /* A hosted surface stays, and the layer takes the new size.  A shared surface needs a new request. */
   if (_layerHost == nil) {
      if (_uid != 0)
         _uidPrevious = _uid;
      _uid = 0;
   }
   _width = width;
   _height = height;
   QDRILayerHost *host = _layerHost;
   pthread_mutex_unlock(&_lock);

   [host resizeToWidth:width height:height];
   return YES;
}

#pragma mark Registration

- (BOOL)registerSurfacesWithRegistry:(QDRIRegistry *)registry
                             timeout:(NSTimeInterval)timeout
                              cookie:(QDRICookie *)cookie
                               error:(NSError **)error
{
   NSMutableArray *surfaces = [NSMutableArray arrayWithCapacity:_count];

   pthread_mutex_lock(&_lock);
   for (NSUInteger i = 0; i < _count; i++)
      [surfaces addObject:(__bridge id) _surfaces[i]];
   pthread_mutex_unlock(&_lock);

   return [(registry ?: QDRIRegistry.shared) registerIOSurfaces:surfaces
                                                             timeout:timeout
                                                              cookie:cookie
                                                               error:error];
}

/* Ask the registry to drop a cookie that nobody will use. */
static void
drop_cookie(QDRIRegistry *registry, QDRICookie cookie)
{
   [(registry ?: QDRIRegistry.shared) fetchObjectForCookie:cookie
                                                   timeout:5
                                                     queue:dispatch_get_global_queue(QOS_CLASS_UTILITY, 0)
                                                completion:^(xpc_object_t object, NSError *error) {}];
}

- (void)beginRegistrationHosted:(BOOL)hosted
                       registry:(QDRIRegistry *)registry
                        timeout:(NSTimeInterval)timeout
{
   QDRILayerHost *host = nil;
   NSArray *surfaces = nil;

   pthread_mutex_lock(&_lock);
   BOOL busy = _registrationState != QDRIRingRegistrationNone;
   pthread_mutex_unlock(&_lock);
   if (busy || (hosted && _layerHost != nil))
      return;

   if (hosted) {
      host = [[QDRILayerHost alloc] initWithWidth:self.width height:self.height];
   } else {
      NSMutableArray *list = [NSMutableArray arrayWithCapacity:_count];

      pthread_mutex_lock(&_lock);
      for (NSUInteger i = 0; i < _count; i++)
         [list addObject:(__bridge id) _surfaces[i]];
      pthread_mutex_unlock(&_lock);
      surfaces = list;
   }

   pthread_mutex_lock(&_lock);
   uint64_t token = ++_registrationToken;
   _registrationState = QDRIRingRegistrationPending;
   _registrationError = nil;
   _registrationHost = host;
   _registrationRegistry = registry;
   _cookieRegistry = registry;
   pthread_mutex_unlock(&_lock);

   QDRIRegistryRegisterHandler completion = ^(QDRICookie cookie, NSError *error) {
      BOOL mine;

      pthread_mutex_lock(&_lock);
      mine = _registrationToken == token && _registrationState == QDRIRingRegistrationPending;
      if (mine) {
         _registrationState = error == nil ? QDRIRingRegistrationReady : QDRIRingRegistrationFailed;
         _registrationCookie = cookie;
         _registrationError = error;
      }
      pthread_mutex_unlock(&_lock);
      /* The client abandoned the registration while it was under way. */
      if (!mine && error == nil)
         drop_cookie(registry, cookie);
   };
   dispatch_queue_t queue = dispatch_get_global_queue(QOS_CLASS_UTILITY, 0);

   if (hosted && host == nil) {
      NSError *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorUnavailable
                                              description:@"this system cannot host a layer"];
      dispatch_async(queue, ^{ completion((QDRICookie){{0}}, error); });
   } else if (hosted) {
      [host registerWithRegistry:registry timeout:timeout queue:queue completion:completion];
   } else {
      [(registry ?: QDRIRegistry.shared) registerIOSurfaces:surfaces timeout:timeout queue:queue
                                                 completion:completion];
   }
}

- (QDRIRingRegistrationState)registrationState
{
   pthread_mutex_lock(&_lock);
   QDRIRingRegistrationState state = _registrationState;
   pthread_mutex_unlock(&_lock);
   return state;
}

- (BOOL)takeRegistrationCookie:(QDRICookie *)cookie error:(NSError **)error
{
   QDRILayerHost *host = nil;
   BOOL ready = NO;

   pthread_mutex_lock(&_lock);
   switch (_registrationState) {
   case QDRIRingRegistrationReady:
      *cookie = _registrationCookie;
      if (_registrationHost != nil)
         _layerHost = _registrationHost;
      ready = YES;
      break;
   case QDRIRingRegistrationFailed:
      if (error != NULL)
         *error = _registrationError;
      host = _registrationHost;
      break;
   default:
      pthread_mutex_unlock(&_lock);
      return NO;
   }
   _registrationState = QDRIRingRegistrationNone;
   _registrationHost = nil;
   _registrationRegistry = nil;
   _registrationError = nil;
   pthread_mutex_unlock(&_lock);

   [host invalidate];
   return ready;
}

- (void)discardCookie:(QDRICookie)cookie
{
   pthread_mutex_lock(&_lock);
   QDRIRegistry *registry = _cookieRegistry;
   pthread_mutex_unlock(&_lock);

   drop_cookie(registry, cookie);
}

- (void)abandonRegistration
{
   QDRILayerHost *host;
   QDRIRegistry *registry;
   QDRICookie cookie;
   BOOL drop;

   pthread_mutex_lock(&_lock);
   drop = _registrationState == QDRIRingRegistrationReady;
   cookie = _registrationCookie;
   host = _registrationHost;
   registry = _registrationRegistry;
   /* A new token makes the answer of a pending registration find nothing, and it drops its own cookie. */
   _registrationToken++;
   _registrationState = QDRIRingRegistrationNone;
   _registrationHost = nil;
   _registrationRegistry = nil;
   _registrationError = nil;
   pthread_mutex_unlock(&_lock);

   if (drop)
      drop_cookie(registry, cookie);
   [host invalidate];
}

- (BOOL)hostLayerWithRegistry:(QDRIRegistry *)registry
                      timeout:(NSTimeInterval)timeout
                       cookie:(QDRICookie *)cookie
                        error:(NSError **)error
{
   if (_layerHost != nil)
      return NO;

   QDRILayerHost *host = [[QDRILayerHost alloc] initWithWidth:self.width height:self.height];

   if (host == nil) {
      if (error != NULL)
         *error = [NSError errorWithQDRIRegistryCode:QDRIRegistryErrorUnavailable
                                              description:@"this system cannot host a layer"];
      return NO;
   }
   if (![host registerWithRegistry:registry timeout:timeout cookie:cookie error:error]) {
      [host invalidate];
      return NO;
   }

   pthread_mutex_lock(&_lock);
   _layerHost = host;
   pthread_mutex_unlock(&_lock);
   return YES;
}

- (void)unhostLayer
{
   pthread_mutex_lock(&_lock);
   QDRILayerHost *host = _layerHost;
   _layerHost = nil;
   pthread_mutex_unlock(&_lock);

   /* Nothing was presented yet, so no handler can run. */
   [host invalidate];
}

- (BOOL)isHosted
{
   pthread_mutex_lock(&_lock);
   BOOL hosted = _layerHost != nil;
   pthread_mutex_unlock(&_lock);
   return hosted;
}

- (unsigned int)uid
{
   pthread_mutex_lock(&_lock);
   unsigned int uid = _uid;
   pthread_mutex_unlock(&_lock);
   return uid;
}

- (void)setUid:(unsigned int)uid
{
   pthread_mutex_lock(&_lock);
   _uid = uid;
   pthread_mutex_unlock(&_lock);
}

#pragma mark Buffers

/* The caller holds _lock. */
- (NSInteger)acquireLocked
{
   for (NSUInteger k = 0; k < _count; k++) {
      NSUInteger i = (_next + k) % _count;

      if (!_busy[i]) {
         _busy[i] = YES;
         _busySince[i] = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
         _next = (i + 1) % _count;
         return (NSInteger) i;
      }
   }
   return -1;
}

- (NSInteger)acquireBuffer
{
   pthread_mutex_lock(&_lock);
   NSInteger result = [self acquireLocked];
   pthread_mutex_unlock(&_lock);
   return result;
}

- (NSInteger)acquireBufferWithTimeout:(NSTimeInterval)timeout
{
   /* The check and the wait share one hold of the lock, so a buffer that comes free in between wakes the wait. */
   pthread_mutex_lock(&_lock);
   NSInteger result = [self acquireLocked];

   if (result < 0 && timeout > 0) {
      /* The wait is relative, so a change of the wall clock does not change it. */
      uint64_t ns = (uint64_t) (timeout * 1e9);
      struct timespec rel = {.tv_sec = (time_t) (ns / 1000000000ull), .tv_nsec = (long) (ns % 1000000000ull)};

      pthread_cond_timedwait_relative_np(&_idle, &_lock, &rel);
      result = [self acquireLocked];
   }
   pthread_mutex_unlock(&_lock);
   return result;
}

- (NSTimeInterval)idleTimeout
{
   pthread_mutex_lock(&_lock);
   NSTimeInterval timeout = (_latencySamples == 0 || _layerHost != nil) ? 1.0 : MIN(MAX(4 * _latency, 0.1), 1.0);
   pthread_mutex_unlock(&_lock);
   return timeout;
}

- (NSUInteger)stealBuffer
{
   pthread_mutex_lock(&_lock);
   for (NSUInteger i = 0; i < _count; i++)
      _busy[i] = NO;
   _epoch++;
   NSUInteger result = _next;
   _busy[result] = YES;
   _busySince[result] = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
   _next = (_next + 1) % _count;
   pthread_mutex_unlock(&_lock);
   return result;
}

- (void)releaseBuffer:(NSUInteger)index
{
   if (index >= _count)
      return;

   pthread_mutex_lock(&_lock);
   _busy[index] = NO;
   pthread_cond_broadcast(&_idle);
   pthread_mutex_unlock(&_lock);
}

/* The completion of a present.  It runs on a Metal thread. */
- (void)presentDoneAtIndex:(NSUInteger)index epoch:(uint64_t)epoch
{
   pthread_mutex_lock(&_lock);
   if (epoch == _epoch)
      _busy[index] = NO;
   _inflight--;
   pthread_cond_broadcast(&_idle);
   pthread_mutex_unlock(&_lock);
}

- (BOOL)presentHostedBuffer:(NSUInteger)index
{
   /* The caller can be a thread without a pool.  Each frame makes autoreleased Metal objects. */
   @autoreleasepool {
      return [self startHostedPresentOfBuffer:index];
   }
}

- (BOOL)startHostedPresentOfBuffer:(NSUInteger)index
{
   if (index >= _count)
      return NO;

   pthread_mutex_lock(&_lock);
   QDRILayerHost *host = _layerHost;
   BOOL pending = _displayPending;
   unsigned int display = _pendingDisplay, scale = _pendingScale;
   uint64_t epoch = _epoch;
   IOSurfaceRef surface = (IOSurfaceRef) CFRetain(_surfaces[index]);

   _displayPending = NO;
   _inflight++;
   pthread_mutex_unlock(&_lock);

   if (host == nil) {
      CFRelease(surface);
      [self presentDoneAtIndex:index epoch:epoch];
      return NO;
   }

   if (pending) {
      host.pixelScale = scale;
      host.displayID = display;
   }

   /* The call can wait for a drawable, so the lock is not held.  The handler holds the ring until the GPU is done. */
   BOOL started = [host presentIOSurface:surface handler:^(BOOL presented) {
      if (!presented)
         os_log_error(OS_LOG_DEFAULT, "QuartzDRI: the copy into the layer failed");
      [self presentDoneAtIndex:index epoch:epoch];
   }];
   CFRelease(surface);

   if (!started)
      [self presentDoneAtIndex:index epoch:epoch];
   return started;
}

#pragma mark Events

+ (BOOL)noteBufferIdleForOwner:(const void *)owner uid:(unsigned int)uid index:(NSUInteger)index
{
   BOOL found = NO;

   pthread_mutex_lock(&list_lock);
   for (QDRIRing *ring = list_head; ring != nil && uid != 0; ring = ring->_listNext) {
      if (ring->_owner != owner)
         continue;
      pthread_mutex_lock(&ring->_lock);
      if (ring->_uid == uid) {
         if (index < ring->_count) {
            if (ring->_busy[index] && ring->_layerHost == nil) {
               double seconds = (double) (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - ring->_busySince[index]) / 1e9;

               /* The longest recent time decays, so one slow frame does not set the timeout for good. */
               ring->_latency = MAX(seconds, ring->_latency * 0.95);
               ring->_latencySamples++;
            }
            ring->_busy[index] = NO;
         }
         pthread_cond_broadcast(&ring->_idle);
         found = YES;
      }
      pthread_mutex_unlock(&ring->_lock);
      if (found)
         break;
   }
   pthread_mutex_unlock(&list_lock);
   return found;
}

+ (BOOL)noteWindowSizeForOwner:(const void *)owner
                           uid:(unsigned int)uid
                         width:(unsigned int)width
                        height:(unsigned int)height
{
   BOOL found = NO;

   pthread_mutex_lock(&list_lock);
   for (QDRIRing *ring = list_head; ring != nil && uid != 0; ring = ring->_listNext) {
      if (ring->_owner != owner)
         continue;
      pthread_mutex_lock(&ring->_lock);
      if (ring->_uid == uid || ring->_uidPrevious == uid) {
         if (width != 0 && height != 0) {
            ring->_windowWidth = width;
            ring->_windowHeight = height;
         } else {
            ring->_geometryWanted = YES;
         }
         ring->_events++;
         found = YES;
      }
      pthread_mutex_unlock(&ring->_lock);
      if (found)
         break;
   }
   pthread_mutex_unlock(&list_lock);

   /* The events of a ring that a resize replaced, and the first event of a new ring, can come before the ring has its
    * uid. */
   if (!found)
      atomic_fetch_add(&lost_generation, 1);
   return found;
}

+ (void)noteDisplayForOwner:(const void *)owner
                        uid:(unsigned int)uid
                    display:(unsigned int)display
                      scale:(unsigned int)scale
{
   BOOL found = NO;

   pthread_mutex_lock(&list_lock);
   for (QDRIRing *ring = list_head; ring != nil && uid != 0; ring = ring->_listNext) {
      if (ring->_owner != owner)
         continue;
      pthread_mutex_lock(&ring->_lock);
      if (ring->_layerHost != nil && (ring->_uid == uid || ring->_uidPrevious == uid)) {
         ring->_pendingDisplay = display;
         ring->_pendingScale = scale;
         ring->_displayPending = YES;
         found = YES;
      }
      pthread_mutex_unlock(&ring->_lock);
      if (found)
         break;
   }
   pthread_mutex_unlock(&list_lock);
}

- (void)noteDisplay:(unsigned int)display scale:(unsigned int)scale
{
   pthread_mutex_lock(&_lock);
   if (_layerHost != nil) {
      _pendingDisplay = display;
      _pendingScale = scale;
      _displayPending = YES;
   }
   pthread_mutex_unlock(&_lock);
}

- (uint64_t)eventCount
{
   pthread_mutex_lock(&_lock);
   uint64_t events = _events;
   pthread_mutex_unlock(&_lock);
   return events;
}

- (NSUInteger)windowWidth
{
   pthread_mutex_lock(&_lock);
   NSUInteger width = _windowWidth;
   pthread_mutex_unlock(&_lock);
   return width;
}

- (NSUInteger)windowHeight
{
   pthread_mutex_lock(&_lock);
   NSUInteger height = _windowHeight;
   pthread_mutex_unlock(&_lock);
   return height;
}

- (void)setWindowWidth:(NSUInteger)width height:(NSUInteger)height
{
   pthread_mutex_lock(&_lock);
   _windowWidth = width;
   _windowHeight = height;
   _geometryWanted = NO;
   _lostSeen = atomic_load(&lost_generation);
   pthread_mutex_unlock(&_lock);
}

- (BOOL)needsGeometry
{
   pthread_mutex_lock(&_lock);
   BOOL wanted = _geometryWanted || _lostSeen != atomic_load(&lost_generation) || _windowWidth == 0;
   pthread_mutex_unlock(&_lock);
   return wanted;
}

- (BOOL)takeGeometryWanted
{
   unsigned int lost = atomic_load(&lost_generation);

   pthread_mutex_lock(&_lock);
   BOOL wanted = _geometryWanted || _lostSeen != lost;
   _geometryWanted = NO;
   _lostSeen = lost;
   pthread_mutex_unlock(&_lock);
   return wanted;
}

- (void)invalidate
{
   [self removeFromList];
   [self abandonRegistration];

   pthread_mutex_lock(&_lock);
   QDRILayerHost *host = _layerHost;
   pthread_mutex_unlock(&_lock);

   /* The handlers of the presents in flight hold the ring, so the surfaces stay until the GPU is done.  The host stays
    * as the ring's layer, so a later present finds it invalid and does not start. */
   [host invalidate];
}

@end
