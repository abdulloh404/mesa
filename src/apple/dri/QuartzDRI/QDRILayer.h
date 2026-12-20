/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRILayer.h
 *
 * The translation between registry objects and CALayers (AppleDRI 1.3, APPLE_DRI_CAP_CALAYERHOST).
 *
 * The client side is QDRILayerHost.  It owns a CAContext whose layer is a CAMetalLayer, and registers the hosting
 * token of the context.  The host side is QDRIHostedLayer.  It takes the token from the registry and makes the
 * layer that shows the content of the client, for a compositor that uses AppKit, and the hosting token for a
 * compositor that attaches the layer itself (xp_window_attach_remote_layer).  The window server composites each frame
 * that the client presents.  The host does no work for a frame.
 *
 * The CAContext, CALayerHost and CAHostingToken classes are not public.  The classes find them at run time, so the
 * library loads and links on a system that does not have them.  +supported tells whether they can work.
 */

#ifndef __QDRI_LAYER_H__
#define __QDRI_LAYER_H__

#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/CALayer.h>

#import <QuartzDRI/QDRIRegistry.h>

NS_ASSUME_NONNULL_BEGIN

/* 'presented' is YES when the GPU has finished the copy of the frame into the layer.  The handler runs on an arbitrary
 * thread, once per call that returned YES.  The surface is free for reuse from then on.
 */
typedef void (^QDRILayerHostPresentHandler)(BOOL presented);

@interface QDRILayerHost : NSObject

/* YES when this system has CAContext with hosting tokens and a Metal device. */
@property (class, readonly) BOOL supported;

/* The size of the layer in pixels.  Return nil when the system cannot host layers or the size is 0. */
- (nullable instancetype)initWithWidth:(NSUInteger)width height:(NSUInteger)height NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@property (readonly) NSUInteger width;
@property (readonly) NSUInteger height;

/* Register the hosting token with 'registry' (+shared when nil), and wait at most 'timeout' seconds.  The cookie goes
 * to the X server in the CreateHostedSurface request.  The registrant must stay alive until the server fetches the
 * token.  Return YES with the cookie, or NO with 'error'. */
- (BOOL)registerWithRegistry:(nullable QDRIRegistry *)registry
                     timeout:(NSTimeInterval)timeout
                      cookie:(QDRICookie *)cookie
                       error:(NSError * _Nullable * _Nullable)error
    NS_REFINED_FOR_SWIFT;

/* The same without blocking: see -[QDRIRegistry registerObject:timeout:queue:completion:]. */
- (void)registerWithRegistry:(nullable QDRIRegistry *)registry
                     timeout:(NSTimeInterval)timeout
                       queue:(dispatch_queue_t)queue
                  completion:(QDRIRegistryRegisterHandler)completion
    NS_SWIFT_NAME(register(registry:timeout:queue:completion:));

/* Change the size of the layer.  Any thread can call it.  Frames that are in flight keep their old size. */
- (void)resizeToWidth:(NSUInteger)width height:(NSUInteger)height;

/* The number of pixels of the layer for each point of the window server, 1 or more.  The size of the layer is in
 * pixels, so a scale of 2 makes a layer of half the size in points that draws each pixel of a frame on one device pixel
 * of a Retina display.  The default is 1.  Any thread can call it.
 */
@property (nonatomic) NSUInteger pixelScale;

/* The display that shows the window, as a CGDirectDisplayID, or 0 if unknown.  The window server can sample a layer at
 * the rate of a faster display than the one of the window.  The frames that this skips only cost work, so a present
 * waits until about one refresh period of this display has passed after the one before.  The rate follows the display
 * of the window when the window moves.  With 0, or a display that has no known refresh rate, the layer paces on its
 * own.  Any thread can call it.
 */
@property (nonatomic) uint32_t displayID;

/* Copy the surface into the next drawable of the layer and present it.  The surface must be BGRA with 8 bits for each
 * channel, and the writes to it must be done.  The call can wait for a drawable, so call it from the render thread.
 * Return NO when it did not start the copy, also when the window server still holds the other drawables of the
 * layer, as for a hidden window.  The handler does not run in that case.  Else it runs once, when the GPU is
 * done with the surface.  A source larger than the layer is clipped, and a smaller one leaves the rest of the frame
 * as it was.
 */
- (BOOL)presentIOSurface:(IOSurfaceRef)surface handler:(nullable QDRILayerHostPresentHandler)handler;

/* Drop the layer and the cached textures.  The X server removes the hosted content when it notices. */
- (void)invalidate;

@end

/* The host side of a hosted layer. */
@interface QDRIHostedLayer : NSObject

/* YES when this system has CALayerHost and hosting tokens. */
@property (class, readonly) BOOL supported;

/* Make the layer for a hosting token that the registry gave out.  Return nil with 'error' if the system cannot host or
 * the token does not decode. */
+ (nullable instancetype)hostedLayerWithHostingToken:(xpc_object_t)token
                                               error:(NSError * _Nullable * _Nullable)error;

/* The hosting token, as the opaque xpc object of the registry.  A compositor that attaches the layer itself passes it
 * on without a look.  The layer holds a reference, and the caller takes its own to keep the token longer. */
@property (nonatomic, readonly) xpc_object_t hostingToken;

/* A layer that shows the content of the client.  It clips to its bounds, and its origin is its top left corner.  The
 * layer is a container of a CALayerHost.  A compositor puts the layer into its tree and sets 'frame'.  The layer
 * shows nothing when the token is not valid. */
@property (nonatomic, readonly) CALayer *layer;

/* The frame of the layer in its superlayer.  The content of the client keeps its size and its top left corner, and
 * the frame clips it. */
@property (nonatomic) CGRect frame;

/* NO after the client of the layer is gone, or after -invalidate. */
@property (nonatomic, readonly, getter=isValid) BOOL valid;

/* The handler runs once, on 'queue', when the client of the layer goes away: the process exits, or the CAContext of the
 * client is destroyed.  It runs at once if that already happened. */
- (void)setInvalidationHandler:(nullable void (^)(QDRIHostedLayer *layer))handler queue:(dispatch_queue_t)queue;

/* Remove the content from the layer and stop to watch the token. */
- (void)invalidate;

@end

@interface QDRIRegistry (Layer)

/* Fetch the hosting token of a cookie.  Single use.  Waits at most 'timeout' seconds.  Return the token, which the
 * caller owns, or nil with 'error'.  An object of the cookie that is no hosting token fails with
 * QDRIRegistryErrorBadRequest.  Needs no Metal and no QuartzCore. */
- (nullable xpc_object_t)fetchHostingTokenForCookie:(QDRICookie)cookie
                                            timeout:(NSTimeInterval)timeout
                                              error:(NSError * _Nullable * _Nullable)error
    NS_SWIFT_NAME(fetchHostingToken(cookie:timeout:));

/* Fetch the token of a cookie and make the layer for it. */
- (nullable QDRIHostedLayer *)fetchHostedLayerForCookie:(QDRICookie)cookie
                                                     timeout:(NSTimeInterval)timeout
                                                       error:(NSError * _Nullable * _Nullable)error
    NS_SWIFT_NAME(fetchHostedLayer(cookie:timeout:));

@end

NS_ASSUME_NONNULL_END

#endif /* __QDRI_LAYER_H__ */
