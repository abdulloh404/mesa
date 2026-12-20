/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRIIOSurface.h
 *
 * The translation between registry objects and IOSurfaces.  A client that renders into shared surfaces (AppleDRI
 * CreateSharedSurface) registers its ring.  The X server fetches the ring by the cookie that the request carries.  The
 * surfaces are the same memory in both processes.
 */

#ifndef __QDRI_IOSURFACE_H__
#define __QDRI_IOSURFACE_H__

#import <Foundation/Foundation.h>
#import <IOSurface/IOSurface.h>
#import <IOSurface/IOSurfaceObjC.h>

#import <QuartzDRI/QDRIRegistry.h>

NS_ASSUME_NONNULL_BEGIN

@interface QDRIRegistry (IOSurface)

/* Register the surfaces as one object.  The array has 1 to 16 elements, each one an IOSurface (an IOSurfaceRef bridges
 * to it).  The order is kept.  The registrant must stay alive until the fetch is done.  Waits at most 'timeout'
 * seconds.  Return YES with the cookie, or NO with 'error'. */
- (BOOL)registerIOSurfaces:(NSArray<IOSurface *> *)surfaces
                   timeout:(NSTimeInterval)timeout
                    cookie:(QDRICookie *)cookie
                     error:(NSError * _Nullable * _Nullable)error
    NS_REFINED_FOR_SWIFT;

/* The same without blocking: see -registerObject:timeout:queue:completion:.  For a caller that holds a lock. */
- (void)registerIOSurfaces:(NSArray<IOSurface *> *)surfaces
                   timeout:(NSTimeInterval)timeout
                     queue:(dispatch_queue_t)queue
                completion:(QDRIRegistryRegisterHandler)completion
    NS_SWIFT_NAME(registerIOSurfaces(_:timeout:queue:completion:));

/* Fetch the surfaces of a cookie.  Single use.  Waits at most 'timeout' seconds.  Return the surfaces in the order of
 * the registration, or nil with 'error'.  An object of the cookie that is no array of IOSurfaces fails with
 * QDRIRegistryErrorBadRequest.  Needs no Metal and no QuartzCore. */
- (nullable NSArray<IOSurface *> *)fetchIOSurfacesForCookie:(QDRICookie)cookie
                                                    timeout:(NSTimeInterval)timeout
                                                      error:(NSError * _Nullable * _Nullable)error
    NS_SWIFT_NAME(fetchIOSurfaces(cookie:timeout:));

@end

NS_ASSUME_NONNULL_END

#endif /* __QDRI_IOSURFACE_H__ */
