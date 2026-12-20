/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRIRing.h
 *
 * The client side of a ring of IOSurfaces that the X server shows in a window (AppleDRI CreateSharedSurface), or that a
 * hosted layer shows (CreateHostedSurface).  The ring makes the surfaces, registers them or a layer with the registry,
 * and keeps the accounting that every client of the X server needs: which buffer is taken, which events of the server
 * free it, the size and the display of the window, and the presents into the hosted layer.  The ring talks no X
 * protocol.  The client sends the requests, and gives the events of the server to the class methods below.
 *
 * A ring is known to the event methods by its owner and its uid.  The owner is any pointer that the client picks and
 * that the events carry again, the Display of the connection.  The uid is the surface id that the reply of the server
 * names.  A ring with no uid takes no events.
 */

#ifndef __QDRI_RING_H__
#define __QDRI_RING_H__

#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>

#import <QuartzDRI/QDRILayer.h>
#import <QuartzDRI/QDRIRegistry.h>

NS_ASSUME_NONNULL_BEGIN

/* The most buffers of a ring. */
extern const NSUInteger QDRIRingMaximumBufferCount;

/* The state of the registration that -beginRegistration... started. */
typedef NS_ENUM(NSInteger, QDRIRingRegistrationState) {
    QDRIRingRegistrationNone,       /* none started, or the result is taken */
    QDRIRingRegistrationPending,    /* the registry has not answered */
    QDRIRingRegistrationReady,      /* a cookie waits for -takeRegistrationCookie:error: */
    QDRIRingRegistrationFailed,     /* an error waits for -takeRegistrationCookie:error: */
};

@interface QDRIRing : NSObject

/* Make a ring of 'count' BGRA surfaces with 8 bits for each channel.  A ring with 'tightlyPacked' has rows of exactly
 * 4 * width bytes, as a driver that writes the rows without a pitch needs.  Other rings have the pitch that IOSurface
 * likes.  Return nil if the size or the count is not valid, or a surface cannot be made. */
- (nullable instancetype)initWithOwner:(nullable const void *)owner
                                 width:(NSUInteger)width
                                height:(NSUInteger)height
                           bufferCount:(NSUInteger)count
                         tightlyPacked:(BOOL)tightlyPacked NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@property (nonatomic, readonly) NSUInteger width;
@property (nonatomic, readonly) NSUInteger height;
@property (nonatomic, readonly) NSUInteger bufferCount;

/* A number that no other ring or size of a ring has had.  A holder of state that depends on the surfaces compares
 * it. */
@property (nonatomic, readonly) uint64_t generation;

/* The surface of a buffer.  The ring keeps it until the next resize. */
- (IOSurfaceRef)surfaceAtIndex:(NSUInteger)index CF_RETURNS_NOT_RETAINED;

/* Replace the surfaces with surfaces of the new size.  The old ones stay valid for the holders of a reference.  All
 * buffers are free then.  The uid of a shared ring goes, because the server needs a new request for the new surfaces,
 * but the events of the old uid still reach the ring.  A hosted ring keeps its uid and its layer takes the new size. */
- (BOOL)resizeSurfacesToWidth:(NSUInteger)width height:(NSUInteger)height;

/* Register the surfaces with the registry (+shared when nil), for CreateSharedSurface.  Waits at most 'timeout'
 * seconds. */
- (BOOL)registerSurfacesWithRegistry:(nullable QDRIRegistry *)registry
                             timeout:(NSTimeInterval)timeout
                              cookie:(QDRICookie *)cookie
                               error:(NSError * _Nullable * _Nullable)error;

/* Make a layer of the size of the ring and register its hosting token, for CreateHostedSurface.  Return NO when this
 * system cannot host a layer or the registry fails.  Only one layer, and only before the first present. */
- (BOOL)hostLayerWithRegistry:(nullable QDRIRegistry *)registry
                      timeout:(NSTimeInterval)timeout
                       cookie:(QDRICookie *)cookie
                        error:(NSError * _Nullable * _Nullable)error;

/* Register without blocking, for a caller that holds a lock.  The call returns at once, and no thread of the library
 * calls a client.  The client reads the state later, from a thread that may send X requests: when it is Ready,
 * -takeRegistrationCookie:error: gives the cookie once, and the client sends CreateSharedSurface or
 * CreateHostedSurface.  The wait ends after 'timeout' seconds with QDRIRegistryErrorTimedOut.  With 'hosted' the
 * ring makes the layer and registers its hosting token, and the layer becomes the ring's layer when the client takes
 * the cookie.  The call does nothing while a registration is pending or its result waits. */
- (void)beginRegistrationHosted:(BOOL)hosted
                       registry:(nullable QDRIRegistry *)registry
                        timeout:(NSTimeInterval)timeout;

@property (nonatomic, readonly) QDRIRingRegistrationState registrationState;

/* Take the result of the registration.  In the state Ready return YES with the cookie.  In the state Failed return NO
 * with the error.  In the other states return NO and set no error.  A taken result ends the registration. */
- (BOOL)takeRegistrationCookie:(QDRICookie *)cookie error:(NSError * _Nullable * _Nullable)error;

/* Ask the registry to drop a cookie that -takeRegistrationCookie:error: gave and that the server did not take, so that
 * it does not wait for the TTL.  A cookie that the server fetched is gone already. */
- (void)discardCookie:(QDRICookie)cookie;

/* End the registration.  The registry drops a cookie that the registration made or will make, so that it does not wait
 * for the TTL.  -invalidate and a resize of the surfaces do this too. */
- (void)abandonRegistration;

/* Drop the layer, when the server did not take it.  Only before the first present. */
- (void)unhostLayer;

@property (nonatomic, readonly, getter=isHosted) BOOL hosted;

/* The surface id that the server gave to the ring, or 0 for none. */
@property (atomic) unsigned int uid;

#pragma mark Buffers

/* Take a buffer that the server does not read, and return its index, or -1 when all are taken.  The buffer stays taken
 * until a BufferIdle event, -releaseBuffer:, or for a hosted ring the end of the GPU copy. */
- (NSInteger)acquireBuffer;

/* Like -acquireBuffer, and wait at most 'timeout' seconds for a buffer to come free. */
- (NSInteger)acquireBufferWithTimeout:(NSTimeInterval)timeout;

/* Take the oldest buffer although the server did not report it idle.  This frees all other buffers, because an event
 * got lost, and the next frames must not wait for events that never come. */
- (NSUInteger)stealBuffer;

/* Give a taken buffer back, when no request or copy went out for it. */
- (void)releaseBuffer:(NSUInteger)index;

/* Copy the buffer into the hosted layer.  The GPU work on the buffer must be done.  The buffer stays taken until the
 * copy is done.  The call applies the display and the scale of the last Changed event first.  Return NO if the copy did
 * not start, and the buffer is free then.  The call can wait for a drawable, so call it from the render thread. */
- (BOOL)presentHostedBuffer:(NSUInteger)index;

#pragma mark Events

/* How long to wait for a BufferIdle event before -stealBuffer.  The server answers each present in about the same
 * time, so the ring measures it: four times the longest recent time between the take of a buffer and its idle event,
 * from 0.1 s to 1 s.  Before the first event, and for a hosted ring, which gets no events, it is 1 s. */
@property (nonatomic, readonly) NSTimeInterval idleTimeout;

/* The BufferIdle event.  Any thread can call it, also with the display lock of Xlib held.  Return NO if no ring has the
 * uid. */
+ (BOOL)noteBufferIdleForOwner:(nullable const void *)owner uid:(unsigned int)uid index:(NSUInteger)index;

/* A Changed event carries the window size, or 0 when the server does not know it.  A ring that a resize replaced still
 * takes the events of its old uid, because the server sent them before it saw the new ring.  After an event that no
 * ring took, every ring asks for the geometry once (-takeGeometryWanted).  Return NO if no ring has the uid. */
+ (BOOL)noteWindowSizeForOwner:(nullable const void *)owner
                           uid:(unsigned int)uid
                         width:(unsigned int)width
                        height:(unsigned int)height;

/* A Changed event carries the display that shows the window and the pixel scale of the server.  Only a hosted ring
 * takes both.  The call only records them, and the next hosted present applies them, because the handler of an event
 * must not call the window server. */
+ (void)noteDisplayForOwner:(nullable const void *)owner
                        uid:(unsigned int)uid
                    display:(unsigned int)display
                      scale:(unsigned int)scale;

/* The same, for the display of the create reply, when the event came before the ring had its uid. */
- (void)noteDisplay:(unsigned int)display scale:(unsigned int)scale;

/* The number of Changed events that the ring has taken. */
@property (nonatomic, readonly) uint64_t eventCount;

/* The size of the window as the server reported it last.  The ring has this size, or it must get it. */
@property (nonatomic, readonly) NSUInteger windowWidth;
@property (nonatomic, readonly) NSUInteger windowHeight;
- (void)setWindowWidth:(NSUInteger)width height:(NSUInteger)height;

/* YES when the window size is unknown, so that the client must read the geometry from the server and then give the
 * answer to -setWindowWidth:height:.  The size is unknown after an event without a size, and after an event that no
 * ring took.  -needsGeometry does not change the state, and -takeGeometryWanted answers YES once. */
@property (nonatomic, readonly) BOOL needsGeometry;
- (BOOL)takeGeometryWanted;

/* Stop to take events, drop the layer, and let the presents in flight end.  The ring and its surfaces stay valid for
 * the handlers of those presents.  Call it before the last reference goes. */
- (void)invalidate;

@end

NS_ASSUME_NONNULL_END

#endif /* __QDRI_RING_H__ */
