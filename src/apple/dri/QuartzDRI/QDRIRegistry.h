/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRIRegistry.h
 *
 * Public Objective-C interface for the libQuartzDRI registry client.  The library brokers cross-process delivery of
 * opaque xpc_object_t instances used by Apple-DRI between X11 clients and the X11 server (mesa, xserver) via the
 * per-user quartzdriregistryd LaunchAgent.  This is the only code that knows how the registry talks.
 *
 * Callers obtain the singleton via +[QDRIRegistry shared].  Each operation has an asynchronous form with a
 * completion queue and handler, and a synchronous form with an explicit timeout.  The translations of an object to
 * IOSurfaces and to layer hosting tokens are in QDRIIOSurface.h and QDRILayer.h.
 */

#ifndef __QDRI_REGISTRY_H__
#define __QDRI_REGISTRY_H__

#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>
#import <string.h>
#import <xpc/xpc.h>

#import <QuartzDRI/QDRIRegistryErrors.h>

NS_ASSUME_NONNULL_BEGIN

/* The capability that names one registered object.  The registry makes it, and the registrant hands the 16 bytes to the
 * process that fetches the object.  Treat it as a secret until the fetch is done.  These are the bytes that the
 * Apple-DRI requests carry, so a server makes a cookie from the bytes of a request with QDRICookieMake(). */
typedef struct QDRICookie {
    uint8_t bytes[16];
} QDRICookie;

NS_INLINE QDRICookie
QDRICookieMake(const uint8_t bytes[_Nonnull 16])
{
    QDRICookie cookie;
    memcpy(cookie.bytes, bytes, sizeof(cookie.bytes));
    return cookie;
}

NS_INLINE BOOL
QDRICookieIsEqual(QDRICookie a, QDRICookie b)
{
    return memcmp(a.bytes, b.bytes, sizeof(a.bytes)) == 0;
}

NS_INLINE NSUUID *
QDRICookieUUID(QDRICookie cookie)
{
    return [[NSUUID alloc] initWithUUIDBytes:cookie.bytes];
}

/* Completion handler for -registerObject:queue:completion:.  On success 'error' is nil and 'cookie' names the object.
 * On failure 'error' is in the QDRIRegistryErrorDomain domain and 'cookie' is all zero. */
typedef void (^QDRIRegistryRegisterHandler)(QDRICookie cookie, NSError * _Nullable error);

/* Completion handler for -fetchObjectForCookie:queue:completion:.  On success 'object' is the registered object and
 * 'error' is nil.  On failure 'object' is nil and 'error' is in the QDRIRegistryErrorDomain domain. */
typedef void (^QDRIRegistryFetchHandler)(xpc_object_t _Nullable object, NSError * _Nullable error);

/* Process-wide registry client.  Uses one XPC connection to '<bundle-prefix>.QuartzDRIRegistry', the per-user daemon.
 * The connection opens on first use and opens again after an invalidation, so a client that starts before the daemon is
 * installed recovers.  Safe to call from any thread.
 *
 * The object is opaque to the daemon.  Mach rights inside it survive the round trip.  The daemon drops an entry when
 * the registering process exits, so the registrant must stay alive until the fetch is done.  An entry lives for 60
 * seconds, serves one fetch, and a process holds a limited number of entries.  Breaking a limit of the daemon fails
 * with QDRIRegistryErrorTooLarge or QDRIRegistryErrorLimitExceeded.
 *
 * The synchronous calls take a timeout in seconds.  They also keep the back-off of the client: a call that ends without
 * an answer makes the next calls fail at once with QDRIRegistryErrorUnavailable for a few seconds, and then one
 * call probes.  This keeps an application that draws many frames from waiting for a lost daemon on every frame.  A call
 * that gets a transport error runs once more, because the daemon can exit between two requests.  The asynchronous
 * calls without a timeout do not use the back-off.  The asynchronous calls with a timeout use it as the synchronous
 * calls do, and they never block: a caller that holds a lock starts the call and reads the result later.
 *
 * Swift imports the asynchronous calls as async throws functions, for example
 * `let cookie = try await QDRIRegistry.shared.register(object: object, queue: queue)`. */
@interface QDRIRegistry : NSObject

@property (class, readonly, strong) QDRIRegistry *shared;

/* Register 'object' with the per-user registry.  On success the completion handler is invoked on 'queue' with the
 * freshly-minted cookie. */
- (void)registerObject:(xpc_object_t)object
                 queue:(dispatch_queue_t)queue
            completion:(QDRIRegistryRegisterHandler)completion
    NS_SWIFT_NAME(register(object:queue:completion:));

/* Fetch a registered object by cookie.  Single use: a fetch consumes the registry entry, and a second fetch of the
 * same cookie fails.  QDRIRegistryErrorUnknownCookie is the typed signal that the cookie was never registered, was
 * already consumed, expired, or lost its registrant. */
- (void)fetchObjectForCookie:(QDRICookie)cookie
                       queue:(dispatch_queue_t)queue
                  completion:(QDRIRegistryFetchHandler)completion
    NS_SWIFT_NAME(fetchObject(cookie:queue:completion:));

/* Register 'object' without blocking.  The completion handler runs on 'queue' once, with the cookie, or with
 * QDRIRegistryErrorTimedOut after 'timeout' seconds, or with the error of the back-off or the transport.  A cookie that
 * the registry makes after the timeout is fetched and dropped, so it does not stay in the registry. */
- (void)registerObject:(xpc_object_t)object
               timeout:(NSTimeInterval)timeout
                 queue:(dispatch_queue_t)queue
            completion:(QDRIRegistryRegisterHandler)completion
    NS_SWIFT_NAME(register(object:timeout:queue:completion:));

/* Fetch an object without blocking, with the rules of -registerObject:timeout:queue:completion:. */
- (void)fetchObjectForCookie:(QDRICookie)cookie
                     timeout:(NSTimeInterval)timeout
                       queue:(dispatch_queue_t)queue
                  completion:(QDRIRegistryFetchHandler)completion
    NS_SWIFT_NAME(fetchObject(cookie:timeout:queue:completion:));

/* Register 'object' and wait at most 'timeout' seconds.  Return YES with the cookie, or NO with 'error'. */
- (BOOL)registerObject:(xpc_object_t)object
               timeout:(NSTimeInterval)timeout
                cookie:(QDRICookie *)cookie
                 error:(NSError * _Nullable * _Nullable)error
    NS_REFINED_FOR_SWIFT;

/* Fetch an object and wait at most 'timeout' seconds.  Return the object, or nil with 'error'.  The caller owns a
 * reference to the object, as for any other xpc object under ARC. */
- (nullable xpc_object_t)fetchObjectForCookie:(QDRICookie)cookie
                                      timeout:(NSTimeInterval)timeout
                                        error:(NSError * _Nullable * _Nullable)error
    NS_SWIFT_NAME(fetchObject(cookie:timeout:));

@end

NS_ASSUME_NONNULL_END

#endif /* __QDRI_REGISTRY_H__ */
