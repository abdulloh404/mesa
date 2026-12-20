/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRIRegistryErrors.m
 *
 * Shared definitions for QDRIRegistry's error vocabulary.  Compiled into both the library and the
 * quartzdriregistryd binary so the two halves construct NSError instances with the same domain and through the
 * same convenience constructor without the daemon having to link the library.
 */

#ifndef QDRI_BUNDLE_PREFIX
#error "QDRI_BUNDLE_PREFIX must be defined at build time"
#endif

#import <QuartzDRI/QDRIRegistryErrors.h>

NS_ASSUME_NONNULL_BEGIN

NSErrorDomain const QDRIRegistryErrorDomain = @QDRI_BUNDLE_PREFIX @".QDRIRegistryErrorDomain";

@implementation NSError (QDRIRegistry)

+ (instancetype)errorWithQDRIRegistryCode:(QDRIRegistryErrorCode)code
                                  description:(nullable NSString *)description
{
    NSDictionary *userInfo = description != nil ? @{NSLocalizedDescriptionKey : description} : nil;
    return [NSError errorWithDomain:QDRIRegistryErrorDomain code:code userInfo:userInfo];
}

@end

NS_ASSUME_NONNULL_END
