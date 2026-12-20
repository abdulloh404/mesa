/*
 * Copyright (c) 2026 Apple Inc.
 * SPDX-License-Identifier: MIT
 */

/*
 * QDRIRegistryPrivate.h
 *
 * Not installed.  Lets the tests point a client at a private instance of the daemon under another Mach service name,
 * and drive the back-off of the synchronous calls with a clock of their own.
 */

#ifndef __QDRI_REGISTRY_PRIVATE_H__
#define __QDRI_REGISTRY_PRIVATE_H__

#import <QuartzDRI/QDRIRegistry.h>

NS_ASSUME_NONNULL_BEGIN

@interface QDRIRegistry (Private)

/* Create a client for the daemon that serves 'name'.  +shared uses '<bundle-prefix>.QuartzDRIRegistry'. */
- (instancetype)initWithMachServiceName:(NSString *)name;

/* The back-off.  'now' is a time in nanoseconds on any clock that the caller keeps.  Every call that gets YES from
 * -backoffAllowsRequestAtTime: ends with -backoffNoteAnswer or -backoffNoteFailureAtTime:.  The first call after the
 * period is a probe: it ends the back-off when it succeeds and restarts the period when it fails.  The period doubles
 * with each failure in a row, up to backoffMaximumPeriodNanoseconds, and an answer resets it. */
- (BOOL)backoffAllowsRequestAtTime:(uint64_t)now;
- (void)backoffNoteAnswer;
- (void)backoffNoteFailureAtTime:(uint64_t)now;
@property (class, readonly) uint64_t backoffPeriodNanoseconds;
@property (class, readonly) uint64_t backoffMaximumPeriodNanoseconds;

/* The process that serves the connection, or 0 while there is none.  The tests kill it. */
@property (readonly) pid_t connectionProcessIdentifier;

@end

NS_ASSUME_NONNULL_END

#endif /* __QDRI_REGISTRY_PRIVATE_H__ */
