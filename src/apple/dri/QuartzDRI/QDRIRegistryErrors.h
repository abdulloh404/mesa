/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRIRegistryErrors.h
 *
 * Shared error domain and codes surfaced by QDRIRegistry.  Pulled into the public umbrella header so external
 * clients can switch on QDRIRegistryErrorCode, and consumed directly by both the library and the
 * quartzdriregistryd binary so they construct NSError instances against the same vocabulary.  Values are stable
 * and never re-numbered.
 */

#ifndef __QDRI_REGISTRY_ERRORS_H__
#define __QDRI_REGISTRY_ERRORS_H__

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

extern NSErrorDomain const QDRIRegistryErrorDomain;

typedef NS_ERROR_ENUM(QDRIRegistryErrorDomain, QDRIRegistryErrorCode) {
    QDRIRegistryErrorUnavailable    = 1, /* registry not reachable */
    QDRIRegistryErrorBadRequest     = 2, /* malformed call, missing fields */
    QDRIRegistryErrorUnknownCookie  = 4, /* fetch: cookie expired or never registered */
    QDRIRegistryErrorInternal       = 5, /* server-side internal error */
    QDRIRegistryErrorTransport      = 6, /* XPC transport error */
    QDRIRegistryErrorTooLarge       = 7, /* register: token exceeds a payload limit */
    QDRIRegistryErrorLimitExceeded  = 8, /* register: too many live entries (retry after a fetch or expiry) */
    QDRIRegistryErrorTimedOut       = 9, /* a call with a timeout got no answer in time */
};

/* Convenience constructor for QDRIRegistryErrorDomain errors.  'description', when non-nil, is stashed under
 * NSLocalizedDescriptionKey in the resulting NSError's userInfo and survives the NSKeyedArchiver round-trip used by
 * the client <-> daemon wire protocol. */
@interface NSError (QDRIRegistry)

+ (instancetype)errorWithQDRIRegistryCode:(QDRIRegistryErrorCode)code
                                  description:(nullable NSString *)description;

@end

NS_ASSUME_NONNULL_END

#endif /* __QDRI_REGISTRY_ERRORS_H__ */
